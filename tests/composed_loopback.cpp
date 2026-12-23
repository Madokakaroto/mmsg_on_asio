#include <mmsg/mmsg.hpp>
#include "support.hpp"

#include <asio/any_io_executor.hpp>
#include <asio/as_tuple.hpp>
#include <asio/bind_allocator.hpp>
#include <asio/bind_cancellation_slot.hpp>
#include <asio/bind_executor.hpp>
#include <asio/bind_immediate_executor.hpp>
#include <asio/buffer.hpp>
#include <asio/cancel_after.hpp>
#include <asio/cancellation_signal.hpp>
#include <asio/co_spawn.hpp>
#include <asio/deferred.hpp>
#include <asio/experimental/awaitable_operators.hpp>
#include <asio/io_context.hpp>
#include <asio/ip/udp.hpp>
#include <asio/post.hpp>
#include <asio/redirect_error.hpp>
#include <asio/strand.hpp>
#include <asio/steady_timer.hpp>
#include <asio/use_awaitable.hpp>
#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <cstdio>
#include <deque>
#include <exception>
#include <future>
#include <memory>
#include <mutex>
#include <string>
#include <string_view>
#include <thread>
#include <type_traits>
#include <utility>
#include <vector>

namespace {

using asio::ip::udp;
using asio::mmsg::udp_mmsg_view;
using socket_t = asio::basic_datagram_socket<udp, asio::any_io_executor>;
using send_desc = asio::mmsg::send_to_message<udp::endpoint>;
using recv_desc = asio::mmsg::recv_from_message<udp::endpoint>;
using namespace std::chrono_literals;

struct state {
  int calls = 0;
  asio::error_code ec{};
  std::size_t count = 0;
};

struct handler {
  state* st = nullptr;
  void operator()(asio::error_code ec, std::size_t n) const {
    ++st->calls;
    st->ec = ec;
    st->count = n;
  }
};

// Shared record for step_probe: records each condition observation, including
// whether the condition ran on the associated strand (FH04 follow-up: the
// condition is copied by value into the state machine, so the location must
// live in the external record, not in the per-copy probe).
struct probe_record {
  std::vector<std::size_t> totals;
  std::vector<asio::error_code> errors;
  std::vector<int> in_strand;
};

// Condition object that records progress and returns a fixed per-round limit.
struct step_probe {
  probe_record* rec = nullptr;
  std::size_t limit = 1;
  std::size_t operator()(const asio::error_code& ec, std::size_t total) const {
    rec->totals.push_back(total);
    rec->errors.push_back(ec);
    return limit;
  }
};

// Validator for a two-round condition trace: exactly [0, 1] with empty errors.
// Inputs [0], [0, 0], [1, 0] or any error must be rejected.
bool trace_ok(const std::vector<std::size_t>& totals,
              const std::vector<asio::error_code>& errors) {
  if (totals.size() != 2 || totals[0] != 0 || totals[1] != 1)
    return false;
  if (errors.size() != totals.size())
    return false;
  for (const auto& e : errors)
    if (e)
      return false;
  return true;
}

// Strand-aware probe: records totals, errors and whether the condition ran on
// the strand, all through the shared external record so every copy of the
// condition (the algorithm takes it by value) writes to the same place.
struct strand_probe {
  probe_record* rec = nullptr;
  asio::strand<asio::io_context::executor_type>* strand = nullptr;
  std::size_t limit = 1;

  std::size_t operator()(const asio::error_code& ec, std::size_t total) const {
    rec->totals.push_back(total);
    rec->errors.push_back(ec);
    rec->in_strand.push_back(strand->running_in_this_thread() != 0 ? 1 : 0);
    return limit;
  }
};

// FH04 validator: the recorded execution-location trace must be exactly
// [1, 1] (both rounds ran on the strand). Empty, single, and any trace with
// a 0 must be rejected. Returns false on mismatch.
bool strand_trace_ok(const std::vector<int>& in_strand) {
  if (in_strand.size() != 2)
    return false;
  return in_strand[0] == 1 && in_strand[1] == 1;
}

// FH04 slot validator: each of the two slots must have been written with the
// expected length, flags==0, expected content and source endpoint.
template <class RecvDesc, class Storage>
bool q05_slot_ok(const RecvDesc& d, const Storage& storage,
                 std::size_t expected_len, const char* expected,
                 const asio::ip::udp::endpoint& expected_source) {
  if (d.bytes_transferred != expected_len || d.flags != 0)
    return false;
  if (d.source != expected_source)
    return false;
  for (std::size_t i = 0; i < expected_len; ++i)
    if (storage[i] != expected[i])
      return false;
  return true;
}

// FH04-R2 diagnostics: format the real recorded traces (never constants).
inline std::string q05_fmt_totals(const std::vector<std::size_t>& v) {
  std::string out = "[";
  for (std::size_t i = 0; i < v.size(); ++i) {
    if (i)
      out += ",";
    out += std::to_string(v[i]);
  }
  out += "]";
  return out;
}

inline std::string q05_fmt_errors(const std::vector<asio::error_code>& v) {
  std::string out = "[";
  for (std::size_t i = 0; i < v.size(); ++i) {
    if (i)
      out += ",";
    out += mmsg_test::ec_text(v[i]);
  }
  out += "]";
  return out;
}

inline std::string q05_fmt_ints(const std::vector<int>& v) {
  std::string out = "[";
  for (std::size_t i = 0; i < v.size(); ++i) {
    if (i)
      out += ",";
    out += std::to_string(v[i]);
  }
  out += "]";
  return out;
}

template <class RecvDesc, class Storage>
void q05_dump_slots(const char* scenario, const RecvDesc& d0,
                    const Storage& s0, const RecvDesc& d1, const Storage& s1,
                    const asio::ip::udp::endpoint& sender_ep) {
  std::fprintf(stderr,
               "Q05 [%s] slots: slot0=(bytes=%zu flags=%d src_port=%u "
               "content=%.1s) slot1=(bytes=%zu flags=%d src_port=%u "
               "content=%.1s) sender_port=%u\n",
               scenario, d0.bytes_transferred, static_cast<int>(d0.flags),
               d0.source.port(), s0.data(), d1.bytes_transferred,
               static_cast<int>(d1.flags), d1.source.port(), s1.data(),
               sender_ep.port());
}

// FH04-R2 self-check helper: prints sample name, input, expected reject and
// actual verdict; returns true when the verdict matches the expectation.
inline bool q05_selfcheck(const char* sample, const char* input,
                          bool expect_accept, bool actual_accept) {
  const bool match = (actual_accept == expect_accept);
  std::fprintf(stderr,
               "Q05 [selfcheck] sample=%s input=%s expected=%s actual=%s "
               "result=%s\n",
               sample, input, expect_accept ? "accept" : "reject",
               actual_accept ? "accept" : "reject", match ? "match" : "MISMATCH");
  return match;
}

// ---- Q01 ----
// FQ01: zero-progress suspension, then really emit pure total / partial /
// terminal (one type per group). The composed layer filters total; partial and
// terminal abort the suspended primitive.
struct q01_event_log {
  std::vector<std::string> events;
  void add(std::string_view e) { events.push_back(std::string(e)); }
};

int run_q01() {
  const udp::endpoint loopback(asio::ip::address_v4::loopback(), 0);

  // ---- Group A: pure total is filtered out, later packets complete ({},2) ----
  {
    asio::io_context io;
    socket_t sender(io, loopback);
    socket_t receiver(io, loopback);
    udp_mmsg_view rv(receiver);

    std::array<std::array<char, 4>, 2> storage{};
    std::array<recv_desc, 2> rx{};
    rx[0].buffers = asio::buffer(storage[0]);
    rx[1].buffers = asio::buffer(storage[1]);
    // Preset sentinels so an unexpected commit is visible.
    rx[0].bytes_transferred = 11;
    rx[0].flags = 22;
    rx[0].source = udp::endpoint(asio::ip::address_v4::loopback(), 33);
    rx[1].bytes_transferred = 44;
    rx[1].flags = 55;
    rx[1].source = udp::endpoint(asio::ip::address_v4::loopback(), 66);
    const auto sent0 = rx[0].source;
    const auto sent1 = rx[1].source;

    asio::cancellation_signal sig;
    q01_event_log log;
    state st;
    auto cond = [&](const asio::error_code&, std::size_t total) -> std::size_t {
      log.add("condition(" + std::to_string(total) + ")");
      return asio::transfer_all()(asio::error_code(), total);
    };
    auto h = asio::bind_cancellation_slot(
        sig.slot(), [&](asio::error_code ec, std::size_t n) {
          ++st.calls;
          st.ec = ec;
          st.count = n;
          log.add("complete(" + std::to_string(ec.value()) + "," +
                  std::to_string(n) + ")");
        });
    asio::async_recvmmsg_from(rv, rx, cond, h);
    // Initiated and suspended: no callback yet, parent slot has a handler.
    if (st.calls != 0)
      return 1;
    if (!sig.slot().has_handler())
      return 2;

    // Emit pure total BEFORE sending any packet.
    log.add("emit(total)");
    sig.emit(asio::cancellation_type::total);
    if (st.calls != 0)
      return 3; // total must not complete the op

    // Total was filtered out: the two packets complete the batch.
    const std::array<char, 1> p1{'a'};
    const std::array<char, 1> p2{'b'};
    asio::post(io, [&] {
      log.add("send(a,b)");
      sender.send_to(asio::buffer(p1), receiver.local_endpoint());
      sender.send_to(asio::buffer(p2), receiver.local_endpoint());
    });
    io.run();
    if (st.calls != 1 || st.ec || st.count != 2)
      return 4;
    if (storage[0][0] != 'a' || storage[1][0] != 'b')
      return 5;
    if (rx[0].bytes_transferred != 1 || rx[1].bytes_transferred != 1)
      return 6;
    if (rx[0].source != sender.local_endpoint() ||
        rx[1].source != sender.local_endpoint())
      return 7;
    // Trace: condition(0) -> emit(total) -> send -> ... -> complete(0,2)
    {
      const auto find = [&](std::string_view e) {
        for (std::size_t i = 0; i < log.events.size(); ++i)
          if (log.events[i] == e)
            return i;
        return log.events.size();
      };
      const auto ci = find("condition(0)");
      const auto ei = find("emit(total)");
      const auto si = find("send(a,b)");
      const auto fi = find("complete(0,2)");
      if (ci == log.events.size() || ei == log.events.size() ||
          si == log.events.size() || fi == log.events.size())
        return 8;
      if (!(ci < ei && ei < si && si < fi))
        return 9;
    }
    (void)sent0;
    (void)sent1;
  }

  // ---- Groups B and C: partial and terminal abort, ({},0) ----
  for (auto type :
       {asio::cancellation_type::partial, asio::cancellation_type::terminal}) {
    asio::io_context io;
    socket_t receiver(io, loopback);
    udp_mmsg_view rv(receiver);

    std::array<std::array<char, 4>, 2> storage{};
    std::array<recv_desc, 2> rx{};
    rx[0].buffers = asio::buffer(storage[0]);
    rx[1].buffers = asio::buffer(storage[1]);
    rx[0].bytes_transferred = 11;
    rx[0].flags = 22;
    rx[0].source = udp::endpoint(asio::ip::address_v4::loopback(), 33);
    rx[1].bytes_transferred = 44;
    rx[1].flags = 55;
    rx[1].source = udp::endpoint(asio::ip::address_v4::loopback(), 66);
    const auto sent0 = rx[0].source;
    const auto sent1 = rx[1].source;

    asio::cancellation_signal sig;
    q01_event_log log;
    state st;
    auto cond = [&](const asio::error_code&, std::size_t total) -> std::size_t {
      log.add("condition(" + std::to_string(total) + ")");
      return 1024;
    };
    auto h = asio::bind_cancellation_slot(
        sig.slot(), [&](asio::error_code ec, std::size_t n) {
          ++st.calls;
          st.ec = ec;
          st.count = n;
          log.add("complete(" + std::to_string(ec.value()) + "," +
                  std::to_string(n) + ")");
        });
    asio::async_recvmmsg_from(rv, rx, cond, h);
    if (st.calls != 0)
      return 10;
    if (!sig.slot().has_handler())
      return 11;

    const char* type_name =
        (type == asio::cancellation_type::partial) ? "partial" : "terminal";
    log.add(std::string("emit(") + type_name + ")");
    sig.emit(type);
    io.run();
    if (st.calls != 1 || st.ec != asio::error::operation_aborted ||
        st.count != 0)
      return 12;
    // Metadata untouched.
    if (rx[0].bytes_transferred != 11 || rx[0].flags != 22 ||
        rx[0].source != sent0)
      return 13;
    if (rx[1].bytes_transferred != 44 || rx[1].flags != 55 ||
        rx[1].source != sent1)
      return 14;
    // Trace: condition(0) -> emit(type) -> complete(1,0)
    {
      const auto find = [&](std::string_view e) {
        for (std::size_t i = 0; i < log.events.size(); ++i)
          if (log.events[i] == e)
            return i;
        return log.events.size();
      };
      const auto ci = find("condition(0)");
      const auto ei = find(std::string("emit(") + type_name + ")");
      const auto fi = [&]() -> std::size_t {
        for (std::size_t i = 0; i < log.events.size(); ++i)
          if (log.events[i].rfind("complete(", 0) == 0)
            return i;
        return log.events.size();
      }();
      if (ci == log.events.size() || ei == log.events.size() ||
          fi == log.events.size())
        return 15;
      if (!(ci < ei && ei < fi))
        return 16;
      // No send events in the partial/terminal groups.
      for (const auto& e : log.events)
        if (e.rfind("send", 0) == 0)
          return 17;
    }
  }

  return 0;
}

// ---- Q02 ----
// FQ02-R2: pure scan over raw allocation events (no booleans pre-computed).
// Only target events count. The first round must be present and released and
// `first_seq < floor` must hold; exactly one active target must exist and its
// sequence number must be >= floor (so a scheduling allocation or a stale
// active target cannot pose as the second round). Sequence numbers are never
// assumed to be 1/2 and addresses are not compared.
struct q02_round_scan {
  bool first_present = false;
  bool first_freed = false;
  std::size_t active_targets = 0;
  std::size_t new_target_seq = 0;
  int new_target_count = 0;
  bool ok = false;
};

inline q02_round_scan inspect_rounds(
    const std::vector<mmsg_test::allocation_event>& events,
    std::size_t first_seq, std::size_t floor) {
  q02_round_scan r;
  if (first_seq == 0 || floor == 0 || !(first_seq < floor))
    return r;
  for (const auto& e : events) {
    if (!e.target)
      continue;
    if (e.seq == first_seq) {
      r.first_present = true;
      r.first_freed = e.freed;
    }
    if (!e.freed) {
      ++r.active_targets;
      if (e.seq >= floor) {
        ++r.new_target_count;
        r.new_target_seq = e.seq;
      }
    }
  }
  r.ok = r.first_present && r.first_freed && r.active_targets == 1 &&
         r.new_target_count == 1;
  return r;
}

// FQ02: first round commits one packet and the second round is initiated, then
// cancellation is emitted from a posted action (never synchronously inside the
// condition). Order must be condition(0) -> condition(1) -> posted emit ->
// final completion; emit exactly once per group.
int run_q02() {
  using mmsg_test::allocation_log;
  using mmsg_test::tracking_allocator;
  const udp::endpoint loopback(asio::ip::address_v4::loopback(), 0);

  // Validator self-check (FQ02-R2): feed raw allocation_event samples into
  // the same inspect_rounds function used by the real groups. Each bad sample
  // must be rejected; the three good samples must be accepted.
  {
    using mmsg_test::allocation_event;
    int pass = 0;
    int total = 0;
    auto check = [&](const char* name, bool expect_ok,
                     const std::vector<allocation_event>& events,
                     std::size_t first_seq, std::size_t floor) {
      ++total;
      const q02_round_scan r = inspect_rounds(events, first_seq, floor);
      const bool good = (r.ok == expect_ok);
      std::fprintf(stderr,
                   "Q02 [selfcheck] sample=%s first_seq=%zu floor=%zu "
                   "first_present=%d first_freed=%d active_targets=%zu "
                   "new_seq=%zu new_count=%d ok=%d expected=%d result=%s\n",
                   name, first_seq, floor, r.first_present ? 1 : 0,
                   r.first_freed ? 1 : 0, r.active_targets, r.new_target_seq,
                   r.new_target_count, r.ok ? 1 : 0, expect_ok ? 1 : 0,
                   good ? "match" : "MISMATCH");
      if (good)
        ++pass;
      return good;
    };
    auto ev = [](std::size_t seq, bool target, bool freed, int* addr) {
      allocation_event e;
      e.seq = seq;
      e.address = addr;
      e.bytes = 64;
      e.target = target;
      e.freed = freed;
      e.type_name = target ? "op" : "scheduler";
      return e;
    };
    int addr_a = 0;
    int addr_b = 0;
    // 1. first round missing (empty log).
    if (!check("first-missing", false, {}, 1, 2))
      return 30;
    // 2. first round present but not released.
    if (!check("first-unfreed", false, {ev(1, true, false, &addr_a)}, 1, 2))
      return 30;
    // 3. only the released first round.
    if (!check("only-released-first", false, {ev(1, true, true, &addr_a)}, 1,
               2))
      return 30;
    // 4. first released + only scheduling allocation after the floor.
    if (!check("only-scheduler-after", false,
               {ev(1, true, true, &addr_a), ev(2, false, false, &addr_b)}, 1,
               2))
      return 30;
    // 5. second round already released before emit.
    if (!check("second-released", false,
               {ev(1, true, true, &addr_a), ev(2, true, true, &addr_b)}, 1, 2))
      return 30;
    // 6. active target earlier than the floor (stale, not the second round).
    if (!check("active-before-floor", false,
               {ev(2, true, true, &addr_a), ev(3, true, false, &addr_a)}, 2,
               5))
      return 30;
    // 7. two active targets.
    if (!check("two-active", false,
               {ev(1, true, true, &addr_a), ev(2, true, false, &addr_a),
                ev(3, true, false, &addr_b)},
               1, 2))
      return 30;
    // 8. good: first released, one new active target at floor.
    if (!check("good-first-released-new-active", true,
               {ev(1, true, true, &addr_a), ev(2, true, false, &addr_b)}, 1, 2))
      return 30;
    // 9. good: scheduler events interleaved between rounds.
    if (!check("good-interleaved-scheduler", true,
               {ev(1, true, true, &addr_a), ev(2, false, true, &addr_b),
                ev(3, true, false, &addr_b)},
               1, 2))
      return 30;
    // 10. good: same address reused by a new sequence number.
    if (!check("good-same-address-new-seq", true,
               {ev(1, true, true, &addr_a), ev(2, false, false, &addr_b),
                ev(3, true, false, &addr_a)},
               1, 2))
      return 30;
    // 11. first_seq >= floor is invalid input and must be rejected.
    if (!check("first-not-before-floor", false,
               {ev(2, true, true, &addr_a), ev(2, true, false, &addr_b)}, 2, 2))
      return 30;
    if (pass != total) {
      std::fprintf(stderr, "Q02 [selfcheck] summary: %d/%d matched\n", pass,
                   total);
      return 30;
    }
    std::fprintf(stderr, "Q02 [selfcheck] summary: %d/%d matched\n", pass,
                 total);
  }

  // Three groups: pure total (then another packet -> 2), partial, terminal.
  for (int group = 0; group < 3; ++group) {
    const asio::cancellation_type type =
        (group == 0)   ? asio::cancellation_type::total
        : (group == 1) ? asio::cancellation_type::partial
                       : asio::cancellation_type::terminal;
    const char* type_name = (group == 1) ? "partial"
                            : (group == 2) ? "terminal"
                                           : "total";

    // Outer state: allocation log, signal, descriptors, arrays, record.
    allocation_log log;
    asio::cancellation_signal sig;
    std::array<std::array<char, 4>, 2> storage{};
    std::array<recv_desc, 2> rx{};
    rx[0].buffers = asio::buffer(storage[0]);
    rx[1].buffers = asio::buffer(storage[1]);
    // Tail sentinels: non-zero and a distinct source.
    rx[1].bytes_transferred = 555;
    rx[1].flags = 66;
    rx[1].source = udp::endpoint(asio::ip::address_v4::loopback(), 77);
    const auto sent1 = rx[1].source;
    q01_event_log log_events;
    state st;
    bool posted = false;
    bool b_sent = false;
    bool gate_failed = false;
    bool emit_ran = false;
    std::size_t first_seq = 0;
    std::size_t second_seq = 0;
    int emit_count = 0;
    int b_sent_count = 0;
    udp::endpoint sender_ep{};
    udp::endpoint receiver_ep{};

    {
      asio::io_context io;
      socket_t sender(io, loopback);
      socket_t receiver(io, loopback);
      udp_mmsg_view rv(receiver);
      sender_ep = sender.local_endpoint();
      receiver_ep = receiver.local_endpoint();

      // Pre-queue only 'a'.
      const std::array<char, 1> pa{'a'};
      sender.send_to(asio::buffer(pa), receiver_ep);

      auto cond = [&](const asio::error_code&, std::size_t total) -> std::size_t {
        log_events.add("condition(" + std::to_string(total) + ")");
        if (total == 1 && !posted) {
          posted = true;
          // Record the sequence floor after the first round so the second
          // round's op allocation can be isolated, then post (never emit
          // synchronously inside the condition).
          const std::size_t next_seq = log.next_seq_number();
          asio::post(io, [&, next_seq] {
            // Before emitting: final callback must not have run, the first
            // item is committed, and the second round must hold a freshly
            // allocated, still-active target op.
            const auto events = log.snapshot_events();
            const q02_round_scan scan =
                inspect_rounds(events, first_seq, next_seq);
            const bool first_committed =
                (rx[0].bytes_transferred == 1 && storage[0][0] == 'a' &&
                 rx[0].flags == 0 && rx[0].source == sender_ep);
            const bool b_not_sent = !b_sent;
            const bool gate = scan.ok;
            std::fprintf(stderr,
                         "Q02 [%s] pre-emit check: calls=%d first_seq=%zu "
                         "floor=%zu first_present=%d first_freed=%d "
                         "active_targets=%zu new_seq=%zu new_count=%d "
                         "first_committed=%d b_not_sent=%d gate=%d\n",
                         type_name, st.calls, first_seq, next_seq,
                         scan.first_present ? 1 : 0, scan.first_freed ? 1 : 0,
                         scan.active_targets, scan.new_target_seq,
                         scan.new_target_count, first_committed ? 1 : 0,
                         b_not_sent ? 1 : 0, gate ? 1 : 0);
            if (st.calls != 0 || !first_committed || !b_not_sent || !gate) {
              gate_failed = true;
              std::fprintf(stderr,
                           "Q02 [%s] gate rejected: expected calls=0 "
                           "first_committed=1 b_not_sent=1 and "
                           "first_present=first_freed=1 active_targets=1 "
                           "new_count=1; got calls=%d first_committed=%d "
                           "b_not_sent=%d first_present=%d first_freed=%d "
                           "active_targets=%zu new_count=%d\n",
                           type_name, st.calls, first_committed ? 1 : 0,
                           b_not_sent ? 1 : 0, scan.first_present ? 1 : 0,
                           scan.first_freed ? 1 : 0, scan.active_targets,
                           scan.new_target_count);
              io.stop();
              return;
            }
            second_seq = scan.new_target_seq;
            emit_ran = true;
            ++emit_count;
            log_events.add(std::string("emit(") + type_name + ")");
            sig.emit(type);
            if (group == 0) {
              // Pure total is filtered: send the second packet afterwards.
              asio::post(io, [&] {
                const std::array<char, 1> pb{'b'};
                ++b_sent_count;
                b_sent = true;
                log_events.add("send(b)");
                sender.send_to(asio::buffer(pb), receiver_ep);
              });
            }
          });
        }
        return 1; // one packet per round
      };

      auto h = asio::bind_cancellation_slot(
          sig.slot(),
          asio::bind_allocator(
              tracking_allocator<char>{&log},
              [&](asio::error_code ec, std::size_t n) {
                ++st.calls;
                st.ec = ec;
                st.count = n;
                log_events.add("complete(" + std::to_string(n) + ")");
              }));

      const std::size_t before = log.next_seq_number();
      asio::async_recvmmsg_from(rv, rx, cond, h);
      if (st.calls != 0) {
        std::fprintf(stderr,
                     "Q02 [%s] callback ran synchronously at initiation\n",
                     type_name);
        return 1;
      }
      // Lock the first round's target op (allocated at initiation).
      if (!log.unique_target_since(before, first_seq)) {
        std::fprintf(stderr,
                     "Q02 [%s] expected exactly one target op allocation "
                     "after seq %zu\n",
                     type_name, before);
        for (const auto& e : log.snapshot_events())
          std::fprintf(stderr,
                       "Q02 [%s]   seq=%zu bytes=%zu target=%d freed=%d\n",
                       type_name, e.seq, e.bytes, e.target ? 1 : 0,
                       e.freed ? 1 : 0);
        return 31;
      }
      io.run();
      const bool first_released_at_end = log.is_freed(first_seq);
      std::fprintf(stderr,
                   "Q02 [%s] first_seq=%zu second_seq=%zu first_freed=%d "
                   "calls=%d ec=%s n=%zu emit_count=%d b_sent_count=%d "
                   "alive=%d\n",
                   type_name, first_seq, second_seq,
                   first_released_at_end ? 1 : 0, st.calls,
                   mmsg_test::ec_text(st.ec).c_str(), st.count, emit_count,
                   b_sent_count, log.alive);
      for (const auto& e : log.snapshot_events())
        std::fprintf(stderr,
                     "Q02 [%s]   seq=%zu bytes=%zu target=%d freed=%d\n",
                     type_name, e.seq, e.bytes, e.target ? 1 : 0,
                     e.freed ? 1 : 0);
    }

    if (gate_failed) {
      std::fprintf(stderr, "Q02 [%s] emit gate rejected the pre-emit state\n",
                   type_name);
      return 32;
    }
    if (!posted) {
      std::fprintf(stderr, "Q02 [%s] never reached total == 1\n", type_name);
      return 2;
    }
    if (!emit_ran || emit_count != 1) {
      std::fprintf(stderr, "Q02 [%s] expected exactly one emit; got %d\n",
                   type_name, emit_count);
      return 11;
    }
    if (st.calls != 1) {
      std::fprintf(stderr, "Q02 [%s] expected 1 final callback; got %d\n",
                   type_name, st.calls);
      return 3;
    }
    if (group == 0) {
      if (st.ec || st.count != 2) {
        std::fprintf(stderr, "Q02 [total] expected ({},2); got (%s,%zu)\n",
                     mmsg_test::ec_text(st.ec).c_str(), st.count);
        return 4;
      }
      if (storage[0][0] != 'a' || storage[1][0] != 'b') {
        std::fprintf(stderr, "Q02 [total] payload mismatch: %c,%c\n",
                     storage[0][0], storage[1][0]);
        return 5;
      }
      if (b_sent_count != 1) {
        std::fprintf(stderr, "Q02 [total] expected b sent once; got %d\n",
                     b_sent_count);
        return 12;
      }
    } else {
      if (st.ec != asio::error::operation_aborted || st.count != 1) {
        std::fprintf(stderr,
                     "Q02 [%s] expected (operation_aborted,1); got (%s,%zu)\n",
                     type_name, mmsg_test::ec_text(st.ec).c_str(), st.count);
        return 6;
      }
      // First item preserved with actual data; tail untouched.
      if (rx[0].bytes_transferred != 1 || storage[0][0] != 'a') {
        std::fprintf(stderr,
                     "Q02 [%s] first slot mismatch: bytes=%zu first=%c\n",
                     type_name, rx[0].bytes_transferred, storage[0][0]);
        return 7;
      }
      if (rx[1].bytes_transferred != 555 || rx[1].flags != 66 ||
          rx[1].source != sent1) {
        std::fprintf(stderr,
                     "Q02 [%s] tail sentinel changed: bytes=%zu flags=%d "
                     "port=%u expected_port=%u\n",
                     type_name, rx[1].bytes_transferred,
                     static_cast<int>(rx[1].flags), rx[1].source.port(),
                     sent1.port());
        return 8;
      }
    }
    // Trace: condition(0) < condition(1) < posted emit < final complete;
    // emit exactly once.
    {
      const auto find_idx = [&](std::string_view e) -> std::size_t {
        for (std::size_t i = 0; i < log_events.events.size(); ++i)
          if (log_events.events[i] == e)
            return i;
        return log_events.events.size();
      };
      const auto c0 = find_idx("condition(0)");
      const auto c1 = find_idx("condition(1)");
      const auto em = find_idx(std::string("emit(") + type_name + ")");
      std::size_t comp = log_events.events.size();
      for (std::size_t i = 0; i < log_events.events.size(); ++i)
        if (log_events.events[i].rfind("complete(", 0) == 0) {
          comp = i;
          break;
        }
      if (c0 == log_events.events.size() || c1 == log_events.events.size() ||
          em == log_events.events.size() || comp == log_events.events.size()) {
        std::fprintf(stderr, "Q02 [%s] missing trace event\n", type_name);
        return 9;
      }
      if (!(c0 < c1 && c1 < em && em < comp)) {
        std::fprintf(stderr,
                     "Q02 [%s] trace order mismatch: c0=%zu c1=%zu em=%zu "
                     "comp=%zu\n",
                     type_name, c0, c1, em, comp);
        return 10;
      }
      int emit_total = 0;
      for (const auto& e : log_events.events)
        if (e.rfind("emit(", 0) == 0)
          ++emit_total;
      if (emit_total != 1) {
        std::fprintf(stderr, "Q02 [%s] emit count=%d expected 1\n",
                     type_name, emit_total);
        return 11;
      }
    }
    // Allocation balance: every allocation (including the second round) was
    // released after the context was destroyed.
    if (!log.balanced()) {
      std::fprintf(stderr, "Q02 [%s] unbalanced allocations alive=%d\n",
                   type_name, log.alive);
      return 13;
    }
  }

  return 0;
}

// ---- Q03 ----
// Close before the second round -> operation_aborted, 1.
int run_q03() {
  asio::io_context io;
  const udp::endpoint loopback(asio::ip::address_v4::loopback(), 0);
  socket_t sender(io, loopback);
  socket_t receiver(io, loopback);
  udp_mmsg_view rv(receiver);

  const std::array<char, 1> p1{'a'};
  sender.send_to(asio::buffer(p1), receiver.local_endpoint());

  std::array<std::array<char, 4>, 2> storage{};
  std::array<recv_desc, 2> rx{};
  rx[0].buffers = asio::buffer(storage[0]);
  rx[1].buffers = asio::buffer(storage[1]);

  state st;
  // Condition: after the first packet is observed (total=1), close the socket
  // synchronously before returning 1, so the second round sees the closed
  // socket and aborts.
  auto cond = [&](const asio::error_code&, std::size_t total) -> std::size_t {
    if (total == 1)
      receiver.close();
    return 1;
  };
  asio::async_recvmmsg_from(rv, rx, cond, handler{&st});
  io.run();
  if (st.calls != 1 || st.ec != asio::error::operation_aborted)
    return 1;
  if (st.count != 1)
    return 2;

#if defined(ASIO_MMSG_BACKEND_IOCP)
  // FQ03 (Windows): inside the condition callback of the first consumed
  // packet, synchronously close/open/bind and immediately send 'z' from a
  // different sender to the new port; confirm readability (non-consuming)
  // before returning 1. The old composed operation must complete with
  // (operation_aborted,1) and never read the new packet.
  {
    asio::io_context io2;
    socket_t sender2(io2, loopback);
    socket_t other_sender(io2, loopback);
    socket_t receiver2(io2, loopback);
    udp_mmsg_view rv2(receiver2);

    const std::array<char, 1> p{'a'};
    sender2.send_to(asio::buffer(p), receiver2.local_endpoint());

    std::array<std::array<char, 4>, 2> s2{};
    std::array<recv_desc, 2> r2{};
    r2[0].buffers = asio::buffer(s2[0]);
    r2[1].buffers = asio::buffer(s2[1]);
    r2[1].bytes_transferred = 555;
    r2[1].flags = 66;
    r2[1].source = udp::endpoint(asio::ip::address_v4::loopback(), 88);
    const auto sent1 = r2[1].source;

    state st2;
    bool injected_before_return = false;
    auto cond2 = [&](const asio::error_code&, std::size_t total) -> std::size_t {
      if (total == 1 && !injected_before_return) {
        asio::error_code ec;
        receiver2.close(ec);
        receiver2.open(udp::v4(), ec);
        receiver2.bind(loopback, ec);
        // New sender, new port, new packet.
        const std::array<char, 1> np{'z'};
        other_sender.send_to(asio::buffer(np), receiver2.local_endpoint());
        asio::error_code avail_ec;
        if (receiver2.available(avail_ec) > 0 && !avail_ec)
          injected_before_return = true;
      }
      return 1;
    };
    asio::async_recvmmsg_from(rv2, r2, cond2, handler{&st2});
    io2.run();
    if (!injected_before_return)
      return 6; // injection did not happen before the condition returned
    if (st2.calls != 1 || st2.ec != asio::error::operation_aborted ||
        st2.count != 1)
      return 3;
    // First slot committed the old packet; tail sentinel unchanged.
    if (r2[0].bytes_transferred != 1 || s2[0][0] != 'a')
      return 7;
    if (r2[0].source != sender2.local_endpoint())
      return 8;
    if (r2[1].bytes_transferred != 555 || r2[1].flags != 66 ||
        r2[1].source != sent1)
      return 9;

    // The new packet 'z' is still available on the reopened socket.
    std::array<char, 4> probe_buf{};
    udp::endpoint from;
    receiver2.non_blocking(true);
    asio::error_code probe_ec;
    auto got = receiver2.receive_from(asio::buffer(probe_buf), from, 0, probe_ec);
    if (probe_ec || got != 1 || probe_buf[0] != 'z')
      return 4;
    if (from != other_sender.local_endpoint())
      return 10;

    if (asio::has_service<asio::detail::select_reactor>(io2))
      return 5;
  }
#endif

  return 0;
}

// ---- Q04 ----
// FQ04: each group binds independent read_sig / write_sig and records both
// sides; sends use per-round limit 1.
//  Group 1: only the pending read is cancelled; peer verifies a1,a2,a3.
//  Group 2: read suspended first; write condition seeing total==1 emits
//           partial synchronously; peer receives x1 asynchronously and echoes
//           it back; verify write (operation_aborted,1), read ({},1), unsent
//           slot sentinel, echoed content, and no extra packet at the peer.
int run_q04() {
  const udp::endpoint loopback(asio::ip::address_v4::loopback(), 0);

  // ---- Group 1: cancel the pending read; write completes 3 ----
  {
    asio::io_context io;
    socket_t a(io, loopback);
    socket_t b(io, loopback);
    a.connect(b.local_endpoint());
    b.connect(a.local_endpoint());
    udp_mmsg_view av(a);

    std::array<char, 8> rstorage{};
    std::array<recv_desc, 1> rx{};
    rx[0].buffers = asio::buffer(rstorage);

    asio::cancellation_signal read_sig;
    asio::cancellation_signal write_sig;
    state read_st;
    state write_st;

    auto rh = asio::bind_cancellation_slot(
        read_sig.slot(), [&](asio::error_code ec, std::size_t n) {
          ++read_st.calls;
          read_st.ec = ec;
          read_st.count = n;
        });
    asio::async_recvmmsg_from(av, rx, asio::transfer_all(), rh);
    if (read_st.calls != 0)
      return 1;

    std::array<std::array<char, 2>, 3> payloads{
        {{'a', '1'}, {'b', '2'}, {'c', '3'}}};
    std::array<asio::mmsg::send_message<>, 3> tx{};
    for (std::size_t i = 0; i < tx.size(); ++i)
      tx[i].buffers = asio::buffer(payloads[i]);

    auto wcond = [](const asio::error_code&, std::size_t) -> std::size_t {
      return 1; // per-round limit 1
    };
    auto wh = asio::bind_cancellation_slot(
        write_sig.slot(), [&](asio::error_code ec, std::size_t n) {
          ++write_st.calls;
          write_st.ec = ec;
          write_st.count = n;
        });
    asio::async_sendmmsg(av, tx, wcond, wh);

    // Cancel only the pending read (terminal).
    if (!read_sig.slot().has_handler())
      return 2;
    read_sig.emit(asio::cancellation_type::terminal);
    io.run();

    if (read_st.calls != 1 || read_st.ec != asio::error::operation_aborted ||
        read_st.count != 0)
      return 3;
    if (write_st.calls != 1 || write_st.ec || write_st.count != 3)
      return 4;

    // Peer B received a1,a2,a3 in order.
    std::array<char, 8> buf{};
    const std::array<std::array<char, 2>, 3> expected{
        {{'a', '1'}, {'b', '2'}, {'c', '3'}}};
    for (const auto& datagram : expected) {
      if (b.receive(asio::buffer(buf)) != 2)
        return 5;
      if (buf[0] != datagram[0] || buf[1] != datagram[1])
        return 6;
    }
  }

  // ---- Group 2: write condition emits partial synchronously; read pending ----
  {
    asio::io_context io;
    socket_t a(io, loopback);
    socket_t b(io, loopback);
    a.connect(b.local_endpoint());
    b.connect(a.local_endpoint());
    udp_mmsg_view av(a);

    std::array<char, 8> rstorage{};
    std::array<recv_desc, 1> rx{};
    rx[0].buffers = asio::buffer(rstorage);

    asio::cancellation_signal read_sig;
    asio::cancellation_signal write_sig;
    state read_st;
    state write_st;

    auto rh = asio::bind_cancellation_slot(
        read_sig.slot(), [&](asio::error_code ec, std::size_t n) {
          ++read_st.calls;
          read_st.ec = ec;
          read_st.count = n;
        });
    asio::async_recvmmsg_from(av, rx, asio::transfer_all(), rh);
    if (read_st.calls != 0)
      return 10;

    std::array<std::array<char, 2>, 2> payloads{{{'x', '1'}, {'y', '2'}}};
    std::array<asio::mmsg::send_message<>, 2> tx{};
    for (std::size_t i = 0; i < tx.size(); ++i)
      tx[i].buffers = asio::buffer(payloads[i]);
    // Sentinel for the unsent second slot.
    tx[1].bytes_transferred = 999;

    int emit_count = 0;
    auto wcond = [&](const asio::error_code&, std::size_t total) -> std::size_t {
      if (total == 1) {
        ++emit_count;
        // Synchronously emit partial between rounds (only once).
        write_sig.emit(asio::cancellation_type::partial);
      }
      return 1;
    };
    auto wh = asio::bind_cancellation_slot(
        write_sig.slot(), [&](asio::error_code ec, std::size_t n) {
          ++write_st.calls;
          write_st.ec = ec;
          write_st.count = n;
        });
    asio::async_sendmmsg(av, tx, wcond, wh);

    // Peer: native async receive of the first packet x1, then echo it back.
    std::array<char, 16> peer_buf{};
    udp::endpoint peer_from;
    bool peer_done = false;
    b.async_receive_from(
        asio::buffer(peer_buf), peer_from,
        [&](asio::error_code ec, std::size_t got) {
          if (ec || got != 2) {
            peer_done = true;
            return;
          }
          b.async_send_to(
              asio::buffer(peer_buf.data(), 2), peer_from,
              [&](asio::error_code, std::size_t) { peer_done = true; });
        });

    io.run();
    if (!peer_done)
      return 11;
    if (write_st.calls != 1 || write_st.ec != asio::error::operation_aborted ||
        write_st.count != 1)
      return 12;
    if (emit_count != 1)
      return 13;
    // Unsent second slot keeps its sentinel.
    if (tx[1].bytes_transferred != 999)
      return 14;
    // The pending read completed normally with the echoed x1.
    if (read_st.calls != 1 || read_st.ec || read_st.count != 1)
      return 15;
    if (rx[0].bytes_transferred != 2 || rstorage[0] != 'x' ||
        rstorage[1] != '1')
      return 16;
    if (rx[0].source != b.local_endpoint())
      return 17;
    // Peer must have no extra packet (y2 was never sent).
    b.non_blocking(true);
    std::array<char, 16> probe_buf{};
    udp::endpoint probe_from;
    asio::error_code probe_ec;
    b.receive_from(asio::buffer(probe_buf), probe_from, 0, probe_ec);
    if (probe_ec != asio::error::would_block)
      return 18;
  }

  return 0;
}

// ---- FM05: drain thread helper ----
// Receives exactly `target` packets from a socket on its own thread. The
// calling thread sets the socket non-blocking, pre-allocates the result
// storage, and then a single RAII receive thread (std::jthread with a
// std::stop_token) owns the socket. The thread signals readiness through a
// promise/future before the receive loop, so the caller only initiates sends
// after ready. It stops on target count, explicit failure, an explicit stop
// request (stop_token), or a monotonic deadline; would_block/try_again yields
// and retries. The calling thread explicitly joins on the normal path
// (waiting for target/deadline); only error/exception paths request stop
// before joining, and the destructor provides a stop+join fallback when the
// worker is still joinable. Results are read after the join.
struct drain_result {
  std::size_t received = 0;
  std::size_t errors = 0;
  bool timed_out = false;
  bool complete = false;
  bool started = false;
  bool ready = false;
  bool joined = false;
  bool exited = false;   // worker reached its exit guard (read after join)
  bool stopped = false;
  bool exception = false;
  std::string error_text;
  std::vector<std::size_t> lengths;
  std::vector<std::array<char, 2>> contents;
  std::vector<udp::endpoint> sources;
};

// FM05-R3B: test-local synchronization hooks. The default (nullptr) path
// performs no waiting and no extra work; self-checks supply a hook to make the
// worker fail before the ready notification or hold the notification until the
// stop token arrives. Hooks run inside the worker's try block.
struct drain_hooks {
  std::function<void(std::stop_token)> before_notify;
  std::function<void(std::stop_token)> after_notify;
};

class drain_session {
public:
  template <class Socket>
  drain_session(Socket& receiver, std::size_t target,
                std::chrono::milliseconds limit,
                const drain_hooks* hooks = nullptr)
      : target_(target), limit_(limit), hooks_(hooks) {
    result_.lengths.reserve(target);
    result_.contents.reserve(target);
    result_.sources.reserve(target);
    ready_future_ = ready_promise_.get_future();
    asio::error_code nb_ec;
    receiver.non_blocking(true, nb_ec);
    if (nb_ec) {
      result_.errors = 1;
      result_.error_text = "non_blocking: " + mmsg_test::ec_text(nb_ec);
      start_error_ = result_.error_text;
      return;
    }
    try {
      worker_ = std::jthread([this, &receiver](std::stop_token st) {
        run(receiver, st);
      });
      started_ = true;
      result_.started = true;
    } catch (const std::exception& e) {
      result_.exception = true;
      result_.error_text = std::string("thread start: ") + e.what();
      start_error_ = result_.error_text;
      started_ = false;
      result_.started = false;
    }
  }

  drain_session(const drain_session&) = delete;
  drain_session& operator=(const drain_session&) = delete;

  // Fallback cleanup: if the worker is still joinable, request stop then
  // join. Normal paths join explicitly before destruction, making this a
  // no-op. When a sink is set, the final snapshot is copied there after the
  // join so an early-returning test caller can still inspect cleanup.
  ~drain_session() {
    if (worker_.joinable()) {
      worker_.request_stop();
      worker_.join();
      result_.joined = true;
      result_.exited = exited_.load(std::memory_order_acquire) != 0;
    }
    if (destructor_sink_)
      *destructor_sink_ = result_;
  }

  // Bounded wait for the receive thread to signal readiness. Distinguishes:
  //  - no thread created (non_blocking or thread-start failure),
  //  - ready timeout (does NOT read any worker-written field),
  //  - notification exception (the worker failed before notifying; the
  //    exception is retrieved from the promise/future),
  //  - normal ready.
  bool wait_ready(std::chrono::milliseconds bound, std::string* why = nullptr) {
    if (!started_) {
      if (why)
        *why = start_error_.empty() ? "not started" : start_error_;
      return false;
    }
    if (ready_future_.wait_for(bound) != std::future_status::ready) {
      if (why)
        *why = "ready timeout";
      return false; // do not read worker-written fields before join
    }
    try {
      ready_future_.get();
    } catch (const std::exception& e) {
      if (why)
        *why = std::string("ready exception: ") + e.what();
      return false;
    } catch (...) {
      if (why)
        *why = "ready exception: unknown";
      return false;
    }
    result_.ready = true;
    return true;
  }

  bool wait_received(std::size_t count,
                     std::chrono::steady_clock::time_point deadline) {
    std::unique_lock lock(progress_mutex_);
    return progress_changed_.wait_until(lock, deadline, [&] {
      return result_.received >= count || exited();
    }) && result_.received >= count;
  }

  // Normal path: wait for the thread to finish on its own (target/deadline).
  void join() {
    if (worker_.joinable()) {
      worker_.join();
      result_.joined = true;
      result_.exited = exited_.load(std::memory_order_acquire) != 0;
    }
  }

  // Error/early-exit path: request stop through the stop_token, then join.
  void request_stop_and_join() {
    if (worker_.joinable())
      worker_.request_stop();
    join();
  }

  // Test-only: copy the final snapshot here after cleanup (see destructor).
  void set_destructor_sink(drain_result* sink) noexcept {
    destructor_sink_ = sink;
  }

  const drain_result& result() const noexcept { return result_; }
  bool exited() const noexcept {
    return exited_.load(std::memory_order_acquire) != 0;
  }

private:
  template <class Socket>
  void run(Socket& receiver, std::stop_token st) {
    struct exit_guard {
      drain_session& session;
      ~exit_guard() {
        {
          const std::lock_guard lock(session.progress_mutex_);
          session.exited_.store(1, std::memory_order_release);
        }
        session.progress_changed_.notify_all();
      }
    } guard{*this};
    bool notified = false;
    try {
      if (hooks_ && hooks_->before_notify)
        hooks_->before_notify(st);
      ready_promise_.set_value();
      notified = true;
      if (hooks_ && hooks_->after_notify)
        hooks_->after_notify(st);
      const auto deadline = std::chrono::steady_clock::now() + limit_;
      std::array<char, 2048> buf{};
      while (result_.received < target_) {
        if (st.stop_requested()) {
          result_.stopped = true;
          break;
        }
        if (std::chrono::steady_clock::now() >= deadline) {
          result_.timed_out = true;
          break;
        }
        udp::endpoint from;
        asio::error_code ec;
        const std::size_t got =
            receiver.receive_from(asio::buffer(buf), from, 0, ec);
        if (ec == asio::error::would_block || ec == asio::error::try_again) {
          std::this_thread::yield();
          continue;
        }
        if (ec) {
          ++result_.errors;
          result_.error_text = "receive: " + mmsg_test::ec_text(ec);
          break;
        }
        result_.lengths.push_back(got);
        std::array<char, 2> content{};
        if (got >= 1)
          content[0] = buf[0];
        if (got >= 2)
          content[1] = buf[1];
        result_.contents.push_back(content);
        result_.sources.push_back(from);
        {
          const std::lock_guard lock(progress_mutex_);
          ++result_.received;
        }
        progress_changed_.notify_one();
      }
      result_.complete = (result_.received == target_);
    } catch (const std::exception& e) {
      result_.exception = true;
      result_.error_text = std::string("exception: ") + e.what();
      if (!notified) {
        // Failure before the ready notification: propagate the exception
        // through the promise instead of reporting a successful ready.
        try {
          ready_promise_.set_exception(std::current_exception());
        } catch (...) {
        }
      }
    } catch (...) {
      result_.exception = true;
      result_.error_text = "unknown exception";
      if (!notified) {
        try {
          ready_promise_.set_exception(std::current_exception());
        } catch (...) {
        }
      }
    }
  }

  std::size_t target_ = 0;
  std::chrono::milliseconds limit_{0};
  const drain_hooks* hooks_ = nullptr;
  drain_result result_;
  std::string start_error_;
  bool started_ = false;
  drain_result* destructor_sink_ = nullptr;
  std::promise<void> ready_promise_;
  std::future<void> ready_future_;
  std::atomic<int> exited_{0};
  std::mutex progress_mutex_;
  std::condition_variable progress_changed_;
  std::jthread worker_;
};

// Convenience wrapper for small samples: start, wait for ready (bounded),
// stop+join if ready failed, otherwise join explicitly, then copy the result
// snapshot (including joined/exited read after the join).
template <class Socket>
drain_result drain_packets(Socket& receiver, std::size_t target,
                           std::chrono::milliseconds limit) {
  drain_session session(receiver, target, limit);
  std::string why;
  if (!session.wait_ready(std::chrono::milliseconds(2000), &why)) {
    session.request_stop_and_join();
    return session.result();
  }
  session.join();
  return session.result();
}

// Shared predicate for the small drain samples (FM05-R3A): a completed
// sample must have started, been ready, joined and exited the worker with no
// receive errors and no exception, and received exactly `expected_received`
// packets; only the incomplete sample may time out. The caller passes the
// expected count (8/8 or 1/5), never the measured value.
inline bool drain_sample_ok(const drain_result& r, std::size_t target,
                            std::size_t expected_received,
                            bool expect_complete) {
  if (expected_received > target)
    return false;
  if (!r.started || !r.ready || !r.joined || !r.exited)
    return false;
  if (r.errors != 0 || r.exception || r.stopped)
    return false;
  if (r.received != expected_received)
    return false;
  if (expect_complete) {
    if (!r.complete || r.timed_out || r.received != target)
      return false;
  } else {
    if (r.complete || !r.timed_out || r.received >= target)
      return false;
  }
  return true;
}

// ---- Q05 ----
// Composed entry with temporary view + deferred, use_awaitable, as_tuple,
// redirect_error, cancel_after, ||/&& and associated strand; each round
// propagates and the final resume happens once, with at least one real partial
// progress.

struct q05_marker_exception : std::exception {};

// Drives one coroutine factory by value: the factory object is moved into the
// co_spawn frame, so the closure stays alive for as long as the coroutine can
// resume. Records completion count, rethrows exceptions, rejects done != 1.
template <class Factory>
void run_checked(asio::io_context& io, Factory factory,
                 int* completions = nullptr) {
  std::exception_ptr eptr;
  int done = 0;
  asio::co_spawn(
      io, std::move(factory),
      [&](std::exception_ptr e) {
        eptr = e;
        ++done;
      });
  io.restart();
  io.run();
  if (completions)
    *completions = done;
  if (eptr)
    std::rethrow_exception(eptr);
  if (done != 1)
    throw std::runtime_error("run_checked: completion count != 1");
}

// Named coroutine used to verify run_checked propagates the marker exception.
asio::awaitable<void> q05_throw_marker(int* marker) {
  co_await asio::post(asio::use_awaitable);
  *marker = 7;
  throw q05_marker_exception{};
}

int run_q05() {
  using namespace asio::experimental::awaitable_operators;
  const udp::endpoint loopback(asio::ip::address_v4::loopback(), 0);

  // ---- 1. temporary view + deferred: first packet pre-queued, second
  //         posted when the condition observes total == 1 (no sync send in
  //         the condition). Two rounds, trace [0, 1]. ----
  {
    asio::io_context io;
    socket_t sender(io, loopback);
    socket_t receiver(io, loopback);

    const std::array<char, 1> p1{'a'};
    const std::array<char, 1> p2{'b'};
    sender.send_to(asio::buffer(p1), receiver.local_endpoint());

    std::array<std::array<char, 4>, 2> storage{};
    std::array<recv_desc, 2> rx{};
    rx[0].buffers = asio::buffer(storage[0]);
    rx[1].buffers = asio::buffer(storage[1]);
    rx[1].bytes_transferred = 777;

    probe_record rec;
    bool first_committed_before_second_sent = false;
    std::size_t limit_seen = 0;
    // Condition: record; when total == 1 post the second packet.
    auto cond = [&](const asio::error_code& ec, std::size_t total) -> std::size_t {
      rec.totals.push_back(total);
      rec.errors.push_back(ec);
      if (total == 1) {
        first_committed_before_second_sent =
            (rx[0].bytes_transferred == 1 && storage[0][0] == 'a');
        asio::post(io, [&] {
          sender.send_to(asio::buffer(p2), receiver.local_endpoint());
        });
      }
      ++limit_seen;
      return 1;
    };

    state st;
    auto op = asio::async_recvmmsg_from(udp_mmsg_view(receiver), rx, cond,
                                        asio::deferred);
    if (!rec.totals.empty())
      return 10; // condition must not run before start
    std::move(op)(handler{&st});
    io.run();
    std::fprintf(stderr,
                 "Q05 [deferred] calls=%d ec=%s n=%zu totals=%s errors=%s "
                 "first_committed=%d\n",
                 st.calls, mmsg_test::ec_text(st.ec).c_str(), st.count,
                 q05_fmt_totals(rec.totals).c_str(),
                 q05_fmt_errors(rec.errors).c_str(),
                 first_committed_before_second_sent ? 1 : 0);
    if (st.calls != 1 || st.ec || st.count != 2) {
      std::fprintf(stderr,
                   "Q05 [deferred] final rejected: expected calls=1 ec=ok "
                   "n=2; got calls=%d ec=%s n=%zu\n",
                   st.calls, mmsg_test::ec_text(st.ec).c_str(), st.count);
      return 1;
    }
    if (!trace_ok(rec.totals, rec.errors)) {
      std::fprintf(stderr,
                   "Q05 [deferred] trace rejected: expected totals=[0,1] "
                   "errors=[ok,ok]; got totals=%s errors=%s\n",
                   q05_fmt_totals(rec.totals).c_str(),
                   q05_fmt_errors(rec.errors).c_str());
      return 12;
    }
    if (!first_committed_before_second_sent) {
      std::fprintf(stderr,
                   "Q05 [deferred] first packet not committed before second "
                   "sent\n");
      return 11;
    }
    // Per-slot checks: sender, length, flags, content.
    if (!q05_slot_ok(rx[0], storage[0], 1, "a", sender.local_endpoint()) ||
        !q05_slot_ok(rx[1], storage[1], 1, "b", sender.local_endpoint())) {
      std::fprintf(stderr,
                   "Q05 [deferred] slot mismatch: expected slot0=(1,flags=0,"
                   "content=a) slot1=(1,flags=0,content=b)\n");
      q05_dump_slots("deferred", rx[0], storage[0], rx[1], storage[1],
                     sender.local_endpoint());
      return 13;
    }
  }

  // Validator self-checks: each bad sample prints name, expected and actual
  // verdict through q05_selfcheck.
  if (!q05_selfcheck("trace_ok([0])", "[0]", false, trace_ok({0}, {})))
    return 18;
  if (!q05_selfcheck("trace_ok([0,0])", "[0,0]",
                     false,
                     trace_ok({0, 0}, {asio::error_code(), asio::error_code()})))
    return 19;
  if (!q05_selfcheck("trace_ok([1,0])", "[1,0]",
                     false,
                     trace_ok({1, 0}, {asio::error_code(), asio::error_code()})))
    return 20;
  if (!q05_selfcheck("trace_ok([0,1] with error)", "[0,1] ec=5",
                     false,
                     trace_ok({0, 1},
                              {asio::error_code(),
                               asio::error_code(5, asio::system_category())})))
    return 21;
  if (!q05_selfcheck("trace_ok([0,1]) good", "[0,1]", true,
                     trace_ok({0, 1}, {asio::error_code(), asio::error_code()})))
    return 22;
  // FH04: strand location validator self-check for empty, single, and any
  // trace containing a 0 must be rejected; [1, 1] must be accepted.
  if (!q05_selfcheck("strand_trace_ok([])", "[]", false,
                     strand_trace_ok({})))
    return 24;
  if (!q05_selfcheck("strand_trace_ok([1])", "[1]", false,
                     strand_trace_ok({1})))
    return 25;
  if (!q05_selfcheck("strand_trace_ok([1,0])", "[1,0]", false,
                     strand_trace_ok({1, 0})))
    return 26;
  if (!q05_selfcheck("strand_trace_ok([0,1])", "[0,1]", false,
                     strand_trace_ok({0, 1})))
    return 27;
  if (!q05_selfcheck("strand_trace_ok([1,1])", "[1,1]", true,
                     strand_trace_ok({1, 1})))
    return 28;

  // ---- 2. use_awaitable, per-round limit 1 (two rounds) ----
  {
    asio::io_context io;
    socket_t sender(io, loopback);
    socket_t receiver(io, loopback);
    udp_mmsg_view rv(receiver);
    const std::array<char, 1> p1{'c'};
    const std::array<char, 1> p2{'d'};
    sender.send_to(asio::buffer(p1), receiver.local_endpoint());
    sender.send_to(asio::buffer(p2), receiver.local_endpoint());

    std::array<std::array<char, 4>, 2> storage{};
    std::array<recv_desc, 2> rx{};
    rx[0].buffers = asio::buffer(storage[0]);
    rx[1].buffers = asio::buffer(storage[1]);

    probe_record rec;
    step_probe cond{&rec, 1};
    std::size_t n = 0;
    int completions = 0;
    run_checked(
        io,
        [&]() -> asio::awaitable<void> {
          n = co_await asio::async_recvmmsg_from(rv, rx, cond,
                                                 asio::use_awaitable);
        },
        &completions);
    std::fprintf(stderr,
                 "Q05 [awaitable] n=%zu completions=%d totals=%s errors=%s\n",
                 n, completions, q05_fmt_totals(rec.totals).c_str(),
                 q05_fmt_errors(rec.errors).c_str());
    if (n != 2 || completions != 1) {
      std::fprintf(stderr,
                   "Q05 [awaitable] final rejected: expected n=2 "
                   "completions=1; got n=%zu completions=%d\n",
                   n, completions);
      return 2;
    }
    // Per-slot checks: sender, length, flags, content.
    if (!q05_slot_ok(rx[0], storage[0], 1, "c", sender.local_endpoint()) ||
        !q05_slot_ok(rx[1], storage[1], 1, "d", sender.local_endpoint())) {
      std::fprintf(stderr,
                   "Q05 [awaitable] slot mismatch: expected slot0=(1,flags=0,"
                   "content=c) slot1=(1,flags=0,content=d)\n");
      q05_dump_slots("awaitable", rx[0], storage[0], rx[1], storage[1],
                     sender.local_endpoint());
      return 14;
    }
    if (!trace_ok(rec.totals, rec.errors)) {
      std::fprintf(stderr,
                   "Q05 [awaitable] trace rejected: expected totals=[0,1] "
                   "errors=[ok,ok]; got totals=%s errors=%s\n",
                   q05_fmt_totals(rec.totals).c_str(),
                   q05_fmt_errors(rec.errors).c_str());
      return 15;
    }
  }

  // ---- 3. as_tuple + cancel_after on a pending read ----
  {
    asio::io_context io;
    socket_t receiver(io, loopback);
    udp_mmsg_view rv(receiver);
    std::array<char, 4> storage{};
    std::array<recv_desc, 1> rx{};
    rx[0].buffers = asio::buffer(storage);

    int completions = 0;
    run_checked(
        io,
        [&]() -> asio::awaitable<void> {
          auto [ec, n] = co_await asio::async_recvmmsg_from(
              rv, rx, asio::transfer_all(),
              asio::cancel_after(40ms, asio::as_tuple(asio::use_awaitable)));
          if (ec != asio::error::operation_aborted || n != 0)
            throw std::runtime_error("q05: cancel_after mismatch");
        },
        &completions);
    if (completions != 1)
      return 3;
  }

  // ---- 4. redirect_error success after a packet arrives ----
  {
    asio::io_context io;
    socket_t sender(io, loopback);
    socket_t receiver(io, loopback);
    udp_mmsg_view rv(receiver);
    std::array<char, 4> storage{};
    std::array<recv_desc, 1> rx{};
    rx[0].buffers = asio::buffer(storage);
    asio::error_code ec;
    std::size_t n = 0;
    int completions = 0;
    asio::post(io, [&] {
      const std::array<char, 2> p{'o', 'k'};
      sender.send_to(asio::buffer(p), receiver.local_endpoint());
    });
    run_checked(
        io,
        [&]() -> asio::awaitable<void> {
          n = co_await asio::async_recvmmsg_from(
              rv, rx, asio::transfer_all(),
              asio::redirect_error(asio::use_awaitable, ec));
        },
        &completions);
    if (ec || n != 1 || completions != 1)
      return 4;
    if (storage[0] != 'o' || storage[1] != 'k')
      return 15;
  }

  // ---- 5. ||: read and timer race, timer wins ----
  {
    asio::io_context io;
    socket_t receiver(io, loopback);
    udp_mmsg_view rv(receiver);
    std::array<char, 4> storage{};
    std::array<recv_desc, 1> rx{};
    rx[0].buffers = asio::buffer(storage);

    bool timer_won = false;
    int completions = 0;
    run_checked(
        io,
        [&]() -> asio::awaitable<void> {
          auto result = co_await (
              asio::async_recvmmsg_from(
                  rv, rx, asio::transfer_all(),
                  asio::as_tuple(asio::use_awaitable)) ||
              asio::steady_timer(io, 30ms).async_wait(asio::use_awaitable));
          if (result.index() != 1)
            throw std::runtime_error("q05: timer did not win ||");
          timer_won = true;
        },
        &completions);
    if (!timer_won || completions != 1)
      return 5;
  }

  // ---- 6. &&: one read and one write on the same socket with a peer echo ----
  {
    asio::io_context io;
    socket_t a(io, loopback);
    socket_t b(io, loopback);
    udp_mmsg_view av(a);
    std::array<char, 4> storage{};
    std::array<recv_desc, 1> rx{};
    rx[0].buffers = asio::buffer(storage);
    const std::array<char, 2> payload{'e', 'o'};
    std::array<send_desc, 1> tx{};
    tx[0].buffers = asio::buffer(payload);
    tx[0].destination = b.local_endpoint();

    // Peer: native async receive then async send echo; endpoint and storage
    // are owned by this frame and outlive io.run().
    std::array<char, 8> peer_storage{};
    udp::endpoint peer_from;
    bool peer_done = false;
    b.async_receive_from(
        asio::buffer(peer_storage), peer_from,
        [&](asio::error_code ec, std::size_t got) {
          if (ec || got != 2) {
            peer_done = true;
            return;
          }
          b.async_send_to(
              asio::buffer(peer_storage.data(), 2), peer_from,
              [&](asio::error_code ec2, std::size_t) {
                (void)ec2;
                peer_done = true;
              });
        });

    std::size_t rn = 0, wn = 0;
    int completions = 0;
    run_checked(
        io,
        [&]() -> asio::awaitable<void> {
          auto [r, w] = co_await (
              asio::async_recvmmsg_from(av, rx, asio::use_awaitable) &&
              asio::async_sendmmsg_to(av, tx, asio::use_awaitable));
          rn = r;
          wn = w;
        },
        &completions);
    if (rn != 1 || wn != 1 || completions != 1)
      return 6;
    if (!peer_done || storage[0] != 'e' || storage[1] != 'o')
      return 16;
  }

  // ---- 7. associated strand: initiated from the same strand, the condition
  //         and the final handler both run on the strand; two rounds [0, 1]. ----
  {
    asio::io_context io;
    socket_t sender(io, loopback);
    socket_t receiver(io, loopback);
    udp_mmsg_view rv(receiver);
    auto strand = asio::make_strand(io);

    const std::array<char, 1> p1{'s'};
    const std::array<char, 1> p2{'t'};
    sender.send_to(asio::buffer(p1), receiver.local_endpoint());
    sender.send_to(asio::buffer(p2), receiver.local_endpoint());

    std::array<std::array<char, 4>, 2> storage{};
    std::array<recv_desc, 2> rx{};
    rx[0].buffers = asio::buffer(storage[0]);
    rx[1].buffers = asio::buffer(storage[1]);

    probe_record rec;
    strand_probe cond{&rec, &strand};
    bool on_strand = false;
    int calls = 0;
    asio::error_code ec_out;
    std::size_t n_out = 0;
    // Initiate from the same strand.
    asio::post(strand, [&] {
      asio::async_recvmmsg_from(
          rv, rx, cond,
          asio::bind_executor(strand, [&](asio::error_code ec, std::size_t n) {
            ++calls;
            ec_out = ec;
            n_out = n;
            on_strand = strand.running_in_this_thread() != 0;
          }));
    });
    io.run();
    std::fprintf(stderr,
                 "Q05 [strand] calls=%d on_strand=%d ec=%s n=%zu totals=%s "
                 "errors=%s location=%s\n",
                 calls, on_strand ? 1 : 0,
                 mmsg_test::ec_text(ec_out).c_str(), n_out,
                 q05_fmt_totals(rec.totals).c_str(),
                 q05_fmt_errors(rec.errors).c_str(),
                 q05_fmt_ints(rec.in_strand).c_str());
    if (calls != 1 || !on_strand || ec_out || n_out != 2) {
      std::fprintf(stderr,
                   "Q05 [strand] final handler mismatch: expected calls=1 "
                   "on_strand=1 ec=ok n=2; got calls=%d on_strand=%d ec=%s "
                   "n=%zu\n",
                   calls, on_strand ? 1 : 0,
                   mmsg_test::ec_text(ec_out).c_str(), n_out);
      return 7;
    }
    if (!trace_ok(rec.totals, rec.errors)) {
      std::fprintf(stderr,
                   "Q05 [strand] condition trace mismatch: expected totals="
                   "[0,1] errors=[ok,ok]; got totals=%s errors=%s\n",
                   q05_fmt_totals(rec.totals).c_str(),
                   q05_fmt_errors(rec.errors).c_str());
      return 16;
    }
    // FH04: the location record lives in the external probe_record and is
    // written by every copy of the condition; it must be exactly [1, 1].
    if (!strand_trace_ok(rec.in_strand)) {
      std::fprintf(stderr,
                   "Q05 [strand] location trace rejected: expected=[1,1] "
                   "actual=%s\n",
                   q05_fmt_ints(rec.in_strand).c_str());
      return 17;
    }
    if (!q05_slot_ok(rx[0], storage[0], 1, "s", sender.local_endpoint()) ||
        !q05_slot_ok(rx[1], storage[1], 1, "t", sender.local_endpoint())) {
      std::fprintf(stderr,
                   "Q05 [strand] slot mismatch: expected slot0=(1,flags=0,"
                   "content=s) slot1=(1,flags=0,content=t)\n");
      q05_dump_slots("strand", rx[0], storage[0], rx[1], storage[1],
                     sender.local_endpoint());
      return 23;
    }
  }

  // ---- 8. helper self-check: run_checked rethrows the marker exception ----
  {
    asio::io_context io;
    int marker = 0;
    bool caught = false;
    try {
      run_checked(io, [&]() -> asio::awaitable<void> {
        co_await q05_throw_marker(&marker);
      });
    } catch (const q05_marker_exception&) {
      caught = true;
    }
    if (!caught || marker != 7)
      return 8;
  }

  return 0;
}

// ---- Q06 ----
// 1500-packet real UDP: composed receive with 1500 slots; the sender posts 16
// packets per batch and only sends the next batch when the receive condition
// observes the window end. Then a 1500-item composed send with a receiver
// draining in parallel, per-round limit 16.
// FM04: helper to decode a 2-byte little-endian sequence number.
inline std::array<char, 2> q06_encode(std::size_t i) noexcept {
  const auto v = static_cast<unsigned>(i);
  return {static_cast<char>(v & 0xffu), static_cast<char>((v >> 8) & 0xffu)};
}
inline std::size_t q06_decode(const char* p) noexcept {
  return static_cast<std::size_t>(static_cast<unsigned char>(p[0])) |
         (static_cast<std::size_t>(static_cast<unsigned char>(p[1])) << 8);
}

// Validates that decoded[i] == i for every slot. Returns the first bad index,
// or npos when all match.
inline std::size_t q06_first_bad_packet(const std::vector<std::size_t>& decoded) {
  for (std::size_t i = 0; i < decoded.size(); ++i)
    if (decoded[i] != i)
      return i;
  return static_cast<std::size_t>(-1);
}

// Validates a receive trace: starts at 0, strictly increasing, ends at total,
// at least two entries (>= 2 rounds). Returns false on any violation.
inline bool q06_trace_ok(const std::vector<std::size_t>& trace,
                         std::size_t total) {
  if (trace.size() < 2)
    return false;
  if (trace.front() != 0 || trace.back() != total)
    return false;
  for (std::size_t i = 1; i < trace.size(); ++i) {
    if (trace[i] <= trace[i - 1])
      return false;
    if (trace[i] > total)
      return false;
  }
  return true;
}

// FM06-R3: per-round send trace check. `rounds` counts valid adjacent
// intervals (trace.size() - 1 for a non-empty trace); `max_step` is the
// largest valid increment; `reason`/`bad_index` identify the first violation.
struct q06_send_check {
  bool ok = false;
  const char* reason = "";
  std::size_t bad_index = static_cast<std::size_t>(-1);
  std::size_t rounds = 0;
  std::size_t max_step = 0;
  std::size_t endpoint = 0;
};

inline q06_send_check q06_check_send_trace(const std::vector<std::size_t>& trace,
                                           std::size_t total,
                                           std::size_t window,
                                           int calls_after_initiate) {
  q06_send_check r;
  if (calls_after_initiate != 0) {
    r.reason = "callback ran at initiation";
    return r;
  }
  if (trace.empty()) {
    r.reason = "empty trace (missing start)";
    return r;
  }
  r.endpoint = trace.back();
  if (trace.front() != 0) {
    r.reason = "missing start (first != 0)";
    r.bad_index = 0;
    return r;
  }
  for (std::size_t i = 1; i < trace.size(); ++i) {
    const std::size_t prev = trace[i - 1];
    if (prev >= total) {
      r.reason = "previous point >= total";
      r.bad_index = i - 1;
      return r;
    }
    if (trace[i] <= prev) {
      r.reason = "non-increasing step";
      r.bad_index = i;
      return r;
    }
    const std::size_t step = trace[i] - prev;
    const std::size_t cap = std::min(window, total - prev);
    if (step > cap) {
      r.reason = "step exceeds window";
      r.bad_index = i;
      return r;
    }
    if (step > r.max_step)
      r.max_step = step;
    ++r.rounds;
  }
  if (trace.back() != total) {
    r.reason = "wrong endpoint";
    r.bad_index = trace.size() - 1;
    return r;
  }
  r.ok = true;
  r.reason = "ok";
  return r;
}

// FM05 self-test: drain_packets must collect pre-queued packets even when the
// caller only starts it after the send completed, and must report a timeout
// (not hang) when fewer than requested packets exist.
int run_fm05() {
  const udp::endpoint loopback(asio::ip::address_v4::loopback(), 0);

  // Predicate self-check: a joined sample with joined/exited cleared must be
  // rejected; the real samples must be accepted.
  {
    drain_result good;
    good.started = true;
    good.ready = true;
    good.joined = true;
    good.exited = true;
    good.complete = true;
    good.received = 8;
    if (!drain_sample_ok(good, 8, 8, true)) {
      std::fprintf(stderr,
                   "FM05 [selfcheck] sample=complete expected=accept "
                   "actual=reject\n");
      return 90;
    }
    drain_result not_joined = good;
    not_joined.joined = false;
    if (drain_sample_ok(not_joined, 8, 8, true)) {
      std::fprintf(stderr,
                   "FM05 [selfcheck] sample=not-joined expected=reject "
                   "actual=accept\n");
      return 91;
    }
    drain_result not_exited = good;
    not_exited.exited = false;
    if (drain_sample_ok(not_exited, 8, 8, true)) {
      std::fprintf(stderr,
                   "FM05 [selfcheck] sample=not-exited expected=reject "
                   "actual=accept\n");
      return 92;
    }
    drain_result timed = good;
    timed.complete = false;
    timed.timed_out = true;
    timed.received = 1;
    if (!drain_sample_ok(timed, 5, 1, false)) {
      std::fprintf(stderr,
                   "FM05 [selfcheck] sample=timeout-valid expected=accept "
                   "actual=reject\n");
      return 93;
    }
    if (drain_sample_ok(timed, 5, 1, true)) {
      std::fprintf(stderr,
                   "FM05 [selfcheck] sample=timeout-complete expected=reject "
                   "actual=accept\n");
      return 94;
    }
    // FM05-R3A: legal timeout snapshot with received changed to 0 or 4, or
    // timed_out cleared, must each be rejected. Print input and expected.
    {
      drain_result zero = timed;
      zero.received = 0;
      if (drain_sample_ok(zero, 5, 1, false)) {
        std::fprintf(stderr,
                     "FM05 [selfcheck] sample=timeout-received-0 "
                     "input=(received=0 target=5 expected=1) expected=reject "
                     "actual=accept\n");
        return 95;
      }
      drain_result four = timed;
      four.received = 4;
      if (drain_sample_ok(four, 5, 1, false)) {
        std::fprintf(stderr,
                     "FM05 [selfcheck] sample=timeout-received-4 "
                     "input=(received=4 target=5 expected=1) expected=reject "
                     "actual=accept\n");
        return 96;
      }
      drain_result no_timeout = timed;
      no_timeout.timed_out = false;
      if (drain_sample_ok(no_timeout, 5, 1, false)) {
        std::fprintf(stderr,
                     "FM05 [selfcheck] sample=timeout-cleared "
                     "input=(received=1 timed_out=0 target=5 expected=1) "
                     "expected=reject actual=accept\n");
        return 97;
      }
    }
  }

  // Pre-queued packets: start draining after all sends completed.
  {
    asio::io_context io;
    socket_t sender(io, loopback);
    socket_t receiver(io, loopback);
    constexpr std::size_t n = 8;
    for (std::size_t i = 0; i < n; ++i) {
      const auto p = q06_encode(i);
      sender.send_to(asio::buffer(p), receiver.local_endpoint());
    }
    const auto res = drain_packets(receiver, n, std::chrono::milliseconds(2000));
    std::fprintf(stderr,
                 "FM05 [pre-queued] received=%zu complete=%d timed_out=%d "
                 "errors=%zu started=%d ready=%d joined=%d exited=%d "
                 "exception=%d\n",
                 res.received, res.complete ? 1 : 0, res.timed_out ? 1 : 0,
                 res.errors, res.started ? 1 : 0, res.ready ? 1 : 0,
                 res.joined ? 1 : 0, res.exited ? 1 : 0,
                 res.exception ? 1 : 0);
    if (!drain_sample_ok(res, n, n, true)) {
      std::fprintf(stderr,
                   "FM05 [pre-queued] sample rejected: expected "
                   "complete=1 received=%zu joined=exited=1 errors=0; got "
                   "complete=%d received=%zu timed_out=%d joined=%d exited=%d "
                   "errors=%zu exception=%d (%s)\n",
                   n, res.complete ? 1 : 0, res.received,
                   res.timed_out ? 1 : 0, res.joined ? 1 : 0,
                   res.exited ? 1 : 0, res.errors,
                   res.exception ? 1 : 0, res.error_text.c_str());
      return 1;
    }
    for (std::size_t i = 0; i < n; ++i)
      if (res.lengths[i] != 2) {
        std::fprintf(stderr,
                     "FM05 [pre-queued] slot %zu length=%zu expected 2\n", i,
                     res.lengths[i]);
        return 2;
      }
  }

  // Insufficient packets: must return an explicit timeout without hanging.
  {
    asio::io_context io;
    socket_t sender(io, loopback);
    socket_t receiver(io, loopback);
    const auto p = q06_encode(0);
    sender.send_to(asio::buffer(p), receiver.local_endpoint());
    const auto res =
        drain_packets(receiver, 5, std::chrono::milliseconds(100));
    std::fprintf(stderr,
                 "FM05 [timeout-sample] received=%zu missing=%zu complete=%d "
                 "timed_out=%d errors=%zu started=%d ready=%d joined=%d "
                 "exited=%d exception=%d\n",
                 res.received, 5 - res.received, res.complete ? 1 : 0,
                 res.timed_out ? 1 : 0, res.errors, res.started ? 1 : 0,
                 res.ready ? 1 : 0, res.joined ? 1 : 0, res.exited ? 1 : 0,
                 res.exception ? 1 : 0);
    if (!drain_sample_ok(res, 5, 1, false)) {
      std::fprintf(stderr,
                   "FM05 [timeout-sample] sample rejected: expected "
                   "timed_out=1 complete=0 received=1 joined=exited=1; got "
                   "timed_out=%d complete=%d received=%zu joined=%d exited=%d "
                   "errors=%zu exception=%d (%s)\n",
                   res.timed_out ? 1 : 0, res.complete ? 1 : 0, res.received,
                   res.joined ? 1 : 0, res.exited ? 1 : 0, res.errors,
                   res.exception ? 1 : 0, res.error_text.c_str());
      return 3;
    }
  }

  // Ready, then a controlled exception on the main thread: the receive thread
  // must observe stop, exit, and be joined; no packet was received.
  {
    asio::io_context io;
    socket_t receiver(io, loopback);
    drain_session session(receiver, 5, std::chrono::milliseconds(5000));
    std::string why;
    if (!session.wait_ready(std::chrono::milliseconds(2000), &why)) {
      session.request_stop_and_join();
      std::fprintf(stderr, "FM05 [exception-sample] ready failed: %s\n",
                   why.c_str());
      return 4;
    }
    bool caught = false;
    try {
      throw std::runtime_error("controlled-main-thread-exception");
    } catch (const std::runtime_error&) {
      caught = true;
      session.request_stop_and_join();
    }
    const drain_result& res = session.result();
    std::fprintf(stderr,
                 "FM05 [exception-sample] caught=%d stopped=%d joined=%d "
                 "exited=%d received=%zu\n",
                 caught ? 1 : 0, res.stopped ? 1 : 0, res.joined ? 1 : 0,
                 res.exited ? 1 : 0, res.received);
    if (!caught || !res.stopped || !res.joined || !res.exited ||
        res.received != 0)
      return 5;
  }

  // FM05-R3B: worker fails before the ready notification. wait_ready must
  // report the exception reason (not a false ready), the caller stops+joins
  // first, and only then reads the final snapshot.
  {
    asio::io_context io;
    socket_t receiver(io, loopback);
    drain_hooks hooks;
    hooks.before_notify = [](std::stop_token) {
      throw std::runtime_error("controlled-pre-ready-failure");
    };
    drain_session session(receiver, 5, std::chrono::milliseconds(5000),
                          &hooks);
    std::string why;
    const bool ready = session.wait_ready(std::chrono::milliseconds(2000), &why);
    session.request_stop_and_join();
    const drain_result& res = session.result();
    std::fprintf(stderr,
                 "FM05 [pre-ready-exception] ready=%d why='%s' snapshot: "
                 "ready=%d exception=%d joined=%d exited=%d stopped=%d "
                 "complete=%d received=%zu\n",
                 ready ? 1 : 0, why.c_str(), res.ready ? 1 : 0,
                 res.exception ? 1 : 0, res.joined ? 1 : 0,
                 res.exited ? 1 : 0, res.stopped ? 1 : 0,
                 res.complete ? 1 : 0, res.received);
    const bool reason_ok =
        why.find("controlled-pre-ready-failure") != std::string::npos;
    if (ready || res.ready || !res.exception || !res.joined || !res.exited ||
        res.complete || res.received != 0 || !reason_ok) {
      std::fprintf(stderr,
                   "FM05 [pre-ready-exception] rejected: expected ready=0 "
                   "why contains controlled-pre-ready-failure exception=1 "
                   "joined=exited=1 complete=0 received=0\n");
      return 6;
    }
  }

  // FM05-R3B: ready timeout. The hook holds the notification until the caller
  // times out and requests stop; wait_ready must return the timeout reason
  // without reading worker fields, then stop+join completes cleanly.
  {
    asio::io_context io;
    socket_t receiver(io, loopback);
    drain_hooks hooks;
    hooks.before_notify = [](std::stop_token st) {
      const auto deadline = std::chrono::steady_clock::now() +
                            std::chrono::milliseconds(2000);
      while (!st.stop_requested() &&
             std::chrono::steady_clock::now() < deadline)
        std::this_thread::yield();
    };
    drain_session session(receiver, 5, std::chrono::milliseconds(5000),
                          &hooks);
    std::string why;
    const bool ready = session.wait_ready(std::chrono::milliseconds(50), &why);
    session.request_stop_and_join();
    const drain_result& res = session.result();
    std::fprintf(stderr,
                 "FM05 [ready-timeout] ready=%d why='%s' snapshot: ready=%d "
                 "exception=%d joined=%d exited=%d stopped=%d complete=%d "
                 "received=%zu\n",
                 ready ? 1 : 0, why.c_str(), res.ready ? 1 : 0,
                 res.exception ? 1 : 0, res.joined ? 1 : 0,
                 res.exited ? 1 : 0, res.stopped ? 1 : 0,
                 res.complete ? 1 : 0, res.received);
    if (ready || res.ready || res.exception || !res.joined || !res.exited ||
        res.complete || res.received != 0 || why != "ready timeout") {
      std::fprintf(stderr,
                   "FM05 [ready-timeout] rejected: expected ready=0 "
                   "why='ready timeout' exception=0 joined=exited=1 "
                   "complete=0 received=0\n");
      return 7;
    }
  }

  // FM05-R3B: ready, then an early return before any initiation. The session
  // destructor must request stop and join; the sink documents completed
  // cleanup and the stop is visible.
  {
    asio::io_context io;
    socket_t receiver(io, loopback);
    drain_result after_early;
    bool initiated = true;
    bool ready = false;
    auto early_return_before_initiate = [&]() {
      drain_session session(receiver, 5, std::chrono::milliseconds(5000));
      session.set_destructor_sink(&after_early);
      std::string why;
      ready = session.wait_ready(std::chrono::milliseconds(2000), &why);
      if (!ready) {
        session.request_stop_and_join();
        after_early = session.result();
        return;
      }
      // Early return before initiating any send: the destructor requests stop
      // and joins; the sink receives the final snapshot.
      initiated = false;
    };
    early_return_before_initiate();
    std::fprintf(stderr,
                 "FM05 [early-return] ready=%d initiated=%d snapshot: ready=%d "
                 "stopped=%d joined=%d exited=%d complete=%d received=%zu\n",
                 ready ? 1 : 0, initiated ? 1 : 0, after_early.ready ? 1 : 0,
                 after_early.stopped ? 1 : 0, after_early.joined ? 1 : 0,
                 after_early.exited ? 1 : 0, after_early.complete ? 1 : 0,
                 after_early.received);
    if (!ready || initiated || !after_early.ready || !after_early.stopped ||
        !after_early.joined || !after_early.exited || after_early.complete ||
        after_early.received != 0) {
      std::fprintf(stderr,
                   "FM05 [early-return] rejected: expected ready=1 initiated=0 "
                   "snapshot ready=1 stopped=1 joined=exited=1 complete=0 "
                   "received=0\n");
      return 8;
    }
  }

  return 0;
}

int run_q06() {
  // Part 1 (FM04): 1500-packet composed receive, suspend first, then post
  // the first 16-packet window; subsequent windows are posted only when the
  // condition observes the previously posted window end.
  {
    asio::io_context io;
    const udp::endpoint loopback(asio::ip::address_v4::loopback(), 0);
    socket_t sender(io, loopback);
    socket_t receiver(io, loopback);
    udp_mmsg_view rv(receiver);

    constexpr std::size_t total = 1500;
    std::vector<std::array<char, 2>> storage(total);
    std::vector<recv_desc> rx(total);
    for (std::size_t i = 0; i < total; ++i)
      rx[i].buffers = asio::buffer(storage[i]);

    std::size_t next_to_send = 0;
    std::size_t window_end = 0;
    std::size_t windows_posted = 0;
    bool post_pending = false;
    bool send_error = false;
    bool overshoot = false;
    std::size_t first_overshoot_index = static_cast<std::size_t>(-1);
    std::vector<std::size_t> trace;
    std::vector<std::size_t> trace_window_end; // parallel to trace

    auto post_window = [&] {
      asio::post(io, [&] {
        post_pending = false;
        if (send_error)
          return;
        const std::size_t remaining = total - next_to_send;
        const std::size_t window = std::min<std::size_t>(16, remaining);
        for (std::size_t k = 0; k < window; ++k, ++next_to_send) {
          const auto p = q06_encode(next_to_send);
          asio::error_code ec;
          const auto n =
              sender.send_to(asio::buffer(p), receiver.local_endpoint(), 0, ec);
          if (ec || n != 2) {
            send_error = true;
            return;
          }
        }
        window_end = next_to_send;
        ++windows_posted;
      });
    };

    state st;
    auto cond = [&](const asio::error_code&, std::size_t seen) -> std::size_t {
      trace.push_back(seen);
      trace_window_end.push_back(window_end);
      if (seen > window_end && !overshoot) {
        overshoot = true; // observed more than was ever posted
        first_overshoot_index = trace.size() - 1;
      }
      if (window_end > 0 && seen == window_end && window_end < total &&
          !post_pending) {
        post_pending = true;
        post_window();
      }
      return seen == total ? 0 : 1024;
    };

    // Hang the composed receive on 1500 independent slots first, then post
    // the first window.
    asio::async_recvmmsg_from(rv, rx, cond, handler{&st});
    const int calls_after_initiate = st.calls;
    if (st.calls != 0) {
      std::fprintf(stderr,
                   "Q06 [recv] expected calls=0 immediately after initiation; "
                   "got %d\n",
                   calls_after_initiate);
      return 100; // must suspend, not complete synchronously
    }
    post_pending = true;
    post_window();
    io.run();

    // ---- FM04-R2 receive diagnostics (after run; never inside the condition) ----
    bool trace_endpoint_from_final_n = false;
    if (trace.empty() || trace.back() != total) {
      trace.push_back(total); // final n as endpoint if condition did not see it
      trace_window_end.push_back(window_end);
      trace_endpoint_from_final_n = true;
    }
    std::fprintf(stderr,
                 "Q06 [recv] calls_after_initiate=%d calls=%d ec=%s n=%zu "
                 "expected_n=%zu windows_posted=%zu trace_entries=%zu "
                 "endpoint_from_final_n=%d send_error=%d overshoot=%d "
                 "first_overshoot_index=%ld\n",
                 calls_after_initiate, st.calls,
                 mmsg_test::ec_text(st.ec).c_str(), st.count, total,
                 windows_posted, trace.size(),
                 trace_endpoint_from_final_n ? 1 : 0, send_error ? 1 : 0,
                 overshoot ? 1 : 0,
                 first_overshoot_index == static_cast<std::size_t>(-1)
                     ? -1
                     : static_cast<long>(first_overshoot_index));
    // Print the compact trace (totals only; window_end parallel list).
    {
      std::fprintf(stderr, "Q06 [recv] trace_totals=");
      for (std::size_t i = 0; i < trace.size(); ++i)
        std::fprintf(stderr, "%s%zu", i ? "," : "", trace[i]);
      std::fprintf(stderr, "\nQ06 [recv] first_window_ends=");
      const std::size_t show = std::min<std::size_t>(12, trace_window_end.size());
      for (std::size_t i = 0; i < show; ++i)
        std::fprintf(stderr, "%s%zu", i ? "," : "", trace_window_end[i]);
      if (trace_window_end.size() > show)
        std::fprintf(stderr, ",...(last=%zu)", trace_window_end.back());
      std::fprintf(stderr, "\n");
    }
    if (send_error) {
      std::fprintf(stderr, "Q06 [recv] send_error set while posting windows\n");
      return 101;
    }
    if (overshoot) {
      std::fprintf(stderr,
                   "Q06 [recv] trace exceeded posted window at index %zu\n",
                   first_overshoot_index);
      return 102;
    }
    if (st.calls != 1 || st.ec || st.count != total) {
      std::fprintf(stderr,
                   "Q06 [recv] final rejected: expected calls=1 ec=ok n=%zu; "
                   "got calls=%d ec=%s n=%zu\n",
                   total, st.calls, mmsg_test::ec_text(st.ec).c_str(),
                   st.count);
      return 103;
    }
    if (!q06_trace_ok(trace, total)) {
      std::fprintf(stderr,
                   "Q06 [recv] trace rejected by q06_trace_ok (entries=%zu)\n",
                   trace.size());
      return 104;
    }

    // Every slot: 2 bytes, flags 0, source sender, decoded index == slot.
    // Count all checks and record the first mismatch per category.
    std::vector<std::size_t> decoded(total);
    std::size_t slots_len_checked = 0;
    std::size_t slots_flags_checked = 0;
    std::size_t slots_source_checked = 0;
    std::size_t first_len_bad = static_cast<std::size_t>(-1);
    std::size_t first_flags_bad = static_cast<std::size_t>(-1);
    std::size_t first_source_bad = static_cast<std::size_t>(-1);
    for (std::size_t i = 0; i < total; ++i) {
      ++slots_len_checked;
      if (rx[i].bytes_transferred != 2 && first_len_bad == static_cast<std::size_t>(-1))
        first_len_bad = i;
      ++slots_flags_checked;
      if (rx[i].flags != 0 && first_flags_bad == static_cast<std::size_t>(-1))
        first_flags_bad = i;
      ++slots_source_checked;
      if (rx[i].source != sender.local_endpoint() &&
          first_source_bad == static_cast<std::size_t>(-1))
        first_source_bad = i;
      decoded[i] = q06_decode(storage[i].data());
    }
    const std::size_t first_bad_packet = q06_first_bad_packet(decoded);
    std::fprintf(stderr,
                 "Q06 [recv] slots_checked=%zu len_checked=%zu flags_checked=%zu "
                 "source_checked=%zu first_len_bad=%ld first_flags_bad=%ld "
                 "first_source_bad=%ld first_bad_packet=%ld\n",
                 slots_len_checked, slots_len_checked, slots_flags_checked,
                 slots_source_checked,
                 first_len_bad == static_cast<std::size_t>(-1)
                     ? -1
                     : static_cast<long>(first_len_bad),
                 first_flags_bad == static_cast<std::size_t>(-1)
                     ? -1
                     : static_cast<long>(first_flags_bad),
                 first_source_bad == static_cast<std::size_t>(-1)
                     ? -1
                     : static_cast<long>(first_source_bad),
                 first_bad_packet == static_cast<std::size_t>(-1)
                     ? -1
                     : static_cast<long>(first_bad_packet));
    if (first_len_bad != static_cast<std::size_t>(-1))
      return 105;
    if (first_flags_bad != static_cast<std::size_t>(-1))
      return 106;
    if (first_source_bad != static_cast<std::size_t>(-1))
      return 107;
    if (first_bad_packet != static_cast<std::size_t>(-1))
      return 108;

    // Self-check: duplicate and swapped packets must be rejected precisely.
    {
      auto dup = decoded;
      dup[7] = dup[6]; // duplicate index 6 at slot 7
      const std::size_t dup_first = q06_first_bad_packet(dup);
      std::fprintf(stderr,
                   "Q06 [recv-selfcheck] sample=duplicate-at-7 expected=7 "
                   "actual=%ld\n",
                   dup_first == static_cast<std::size_t>(-1)
                       ? -1
                       : static_cast<long>(dup_first));
      if (dup_first != 7)
        return 109;
      auto swapped = decoded;
      std::swap(swapped[3], swapped[4]);
      const std::size_t swap_first = q06_first_bad_packet(swapped);
      std::fprintf(stderr,
                   "Q06 [recv-selfcheck] sample=swap-3-4 expected=3 "
                   "actual=%ld\n",
                   swap_first == static_cast<std::size_t>(-1)
                       ? -1
                       : static_cast<long>(swap_first));
      if (swap_first != 3)
        return 110;
    }
    // Self-check: bad traces must be rejected.
    {
      const bool t1 = q06_trace_ok({0}, total);
      const bool t2 = q06_trace_ok({0, 0, total}, total);
      const bool t3 = q06_trace_ok({0, 100}, total);
      std::fprintf(stderr,
                   "Q06 [recv-selfcheck] sample=trace([0]) accepted=%d "
                   "sample=trace([0,0,total]) accepted=%d "
                   "sample=trace([0,100]) accepted=%d expected=(0,0,0)\n",
                   t1 ? 1 : 0, t2 ? 1 : 0, t3 ? 1 : 0);
      if (t1)
        return 111;
      if (t2)
        return 112;
      if (t3)
        return 113;
    }
  }

  // Part 2: 1500-item composed send with per-round limit 16 and parallel
  // drain (FM05/FM06 refine this).
  {
    asio::io_context io;
    const udp::endpoint loopback(asio::ip::address_v4::loopback(), 0);
    socket_t sender(io, loopback);
    socket_t receiver(io, loopback);
    udp_mmsg_view sv(sender);

    constexpr std::size_t total = 1500;
    std::vector<std::array<char, 2>> payloads(total);
    std::vector<send_desc> tx(total);
    for (std::size_t i = 0; i < total; ++i) {
      payloads[i] = q06_encode(i);
      tx[i].buffers = asio::buffer(payloads[i]);
      tx[i].destination = receiver.local_endpoint();
    }

    std::vector<std::size_t> observed;
    state st;
    int calls_after_initiate = -1;

    // FM05 follow-up: the receive thread is created first and must signal
    // ready before the main thread initiates the composed send. The normal
    // path joins explicitly after io.run() returns; an exception requests
    // stop and joins before rethrowing.
    constexpr auto drain_limit = 10s;
    drain_session session(receiver, total, drain_limit);
    std::string why;
    if (!session.wait_ready(std::chrono::milliseconds(2000), &why)) {
      session.request_stop_and_join();
      const drain_result& failed = session.result();
      std::fprintf(stderr,
                   "Q06 [drain] ready failed: %s; snapshot: ready=%d "
                   "joined=%d exited=%d stopped=%d received=%zu\n",
                   why.c_str(), failed.ready ? 1 : 0, failed.joined ? 1 : 0,
                   failed.exited ? 1 : 0, failed.stopped ? 1 : 0,
                   failed.received);
      return 60;
    }
    std::fprintf(stderr, "Q06 [drain] ready\n");
    const auto drain_deadline = std::chrono::steady_clock::now() + drain_limit;
    auto cond = [&](const asio::error_code& ec, std::size_t seen) -> std::size_t {
      observed.push_back(seen);
      // Keep one send window in flight even when the drain thread is descheduled.
      if (ec || seen == total || !session.wait_received(seen, drain_deadline))
        return 0;
      return 16;
    };
    try {
      asio::async_sendmmsg_to(sv, tx, cond, handler{&st});
      calls_after_initiate = st.calls;
      std::fprintf(stderr, "Q06 [drain] initiated calls_after_initiate=%d\n",
                   calls_after_initiate);
      io.run();
    } catch (...) {
      session.request_stop_and_join();
      throw;
    }
    session.join();
    const drain_result& drained = session.result();
    std::fprintf(stderr,
                 "Q06 [drain] after join: received=%zu complete=%d timed_out=%d "
                 "errors=%zu stopped=%d exception=%d ready=%d joined=%d "
                 "exited=%d missing=%zu\n",
                 drained.received, drained.complete ? 1 : 0,
                 drained.timed_out ? 1 : 0, drained.errors,
                 drained.stopped ? 1 : 0, drained.exception ? 1 : 0,
                 drained.ready ? 1 : 0, drained.joined ? 1 : 0,
                 drained.exited ? 1 : 0, total - drained.received);
    if (!drained.ready || !drained.complete || !drained.joined ||
        !drained.exited || drained.stopped || drained.exception ||
        drained.timed_out || drained.errors != 0 || drained.received != total) {
      std::fprintf(stderr,
                   "Q06 [drain] thread state rejected: expected ready=complete="
                   "joined=exited=1 stopped=exception=timed_out=errors=0 "
                   "received=%zu; got ready=%d complete=%d joined=%d exited=%d "
                   "stopped=%d exception=%d timed_out=%d errors=%zu "
                   "received=%zu missing=%zu (%s)\n",
                   total, drained.ready ? 1 : 0, drained.complete ? 1 : 0,
                   drained.joined ? 1 : 0, drained.exited ? 1 : 0,
                   drained.stopped ? 1 : 0, drained.exception ? 1 : 0,
                   drained.timed_out ? 1 : 0, drained.errors,
                   drained.received, total - drained.received,
                   drained.error_text.c_str());
      return 61;
    }
    if (st.calls != 1 || st.ec || st.count != total) {
      std::fprintf(stderr,
                   "Q06 [send] final rejected: expected calls=1 ec=ok n=%zu; "
                   "got calls=%d ec=%s n=%zu (calls_after_initiate=%d)\n",
                   total, st.calls, mmsg_test::ec_text(st.ec).c_str(),
                   st.count, calls_after_initiate);
      return 3;
    }

    // Per-packet verification: source, length, decoded sequence, content.
    if (!drained.complete || drained.timed_out || drained.errors != 0 ||
        drained.received != total) {
      std::fprintf(stderr,
                   "Q06 [send] drain rejected: complete=%d timed_out=%d "
                   "errors=%zu received=%zu expected=%zu\n",
                   drained.complete ? 1 : 0, drained.timed_out ? 1 : 0,
                   drained.errors, drained.received, total);
      return 5;
    }
    std::vector<std::size_t> decoded(total);
    std::size_t first_len_bad = static_cast<std::size_t>(-1);
    std::size_t first_source_bad = static_cast<std::size_t>(-1);
    std::size_t first_tx_len_bad = static_cast<std::size_t>(-1);
    std::size_t decoded_checked = 0;
    for (std::size_t i = 0; i < total; ++i) {
      if (drained.lengths[i] != 2 && first_len_bad == static_cast<std::size_t>(-1))
        first_len_bad = i;
      decoded[i] = q06_decode(drained.contents[i].data());
      ++decoded_checked;
      if (drained.sources[i] != sender.local_endpoint() &&
          first_source_bad == static_cast<std::size_t>(-1))
        first_source_bad = i;
      if (tx[i].bytes_transferred != 2 &&
          first_tx_len_bad == static_cast<std::size_t>(-1))
        first_tx_len_bad = i;
    }
    const std::size_t first_bad_packet = q06_first_bad_packet(decoded);

    // FM06-R3: raw observed values; append the measured final n only when the
    // condition did not already observe it, then compare every point against
    // the expected total (1500).
    std::vector<std::size_t> trace = observed;
    bool endpoint_from_final_n = false;
    if (trace.empty() || trace.back() != st.count) {
      trace.push_back(st.count);
      endpoint_from_final_n = true;
    }
    const q06_send_check chk =
        q06_check_send_trace(trace, total, 16, calls_after_initiate);
    std::fprintf(stderr,
                 "Q06 [send] calls_after_initiate=%d observed_entries=%zu "
                 "trace_entries=%zu rounds=%zu endpoint=%zu "
                 "endpoint_from_final_n=%d max_step=%zu ok=%d reason='%s' "
                 "bad_index=%ld decoded_checked=%zu first_bad_packet=%ld "
                 "first_len_bad=%ld first_source_bad=%ld "
                 "first_tx_len_bad=%ld\n",
                 calls_after_initiate, observed.size(), trace.size(),
                 chk.rounds, chk.endpoint, endpoint_from_final_n ? 1 : 0,
                 chk.max_step, chk.ok ? 1 : 0, chk.reason,
                 chk.bad_index == static_cast<std::size_t>(-1)
                     ? -1
                     : static_cast<long>(chk.bad_index),
                 decoded_checked,
                 first_bad_packet == static_cast<std::size_t>(-1)
                     ? -1
                     : static_cast<long>(first_bad_packet),
                 first_len_bad == static_cast<std::size_t>(-1)
                     ? -1
                     : static_cast<long>(first_len_bad),
                 first_source_bad == static_cast<std::size_t>(-1)
                     ? -1
                     : static_cast<long>(first_source_bad),
                 first_tx_len_bad == static_cast<std::size_t>(-1)
                     ? -1
                     : static_cast<long>(first_tx_len_bad));
    {
      std::fprintf(stderr, "Q06 [send] trace=[");
      for (std::size_t i = 0; i < trace.size(); ++i)
        std::fprintf(stderr, "%s%zu", i ? "," : "", trace[i]);
      std::fprintf(stderr, "]\n");
    }
    if (first_len_bad != static_cast<std::size_t>(-1))
      return 50;
    if (first_source_bad != static_cast<std::size_t>(-1))
      return 51;
    if (first_tx_len_bad != static_cast<std::size_t>(-1))
      return 52;
    if (first_bad_packet != static_cast<std::size_t>(-1))
      return 53;
    if (calls_after_initiate != 0) {
      std::fprintf(stderr,
                   "Q06 [send] callback ran at initiation: calls=%d expected=0\n",
                   calls_after_initiate);
      return 56;
    }
    if (!chk.ok) {
      std::fprintf(stderr,
                   "Q06 [send] trace rejected: reason='%s' bad_index=%ld "
                   "endpoint=%zu expected_endpoint=%zu\n",
                   chk.reason,
                   chk.bad_index == static_cast<std::size_t>(-1)
                       ? -1
                       : static_cast<long>(chk.bad_index),
                   chk.endpoint, total);
      return 54;
    }
    if (chk.rounds < 94) {
      std::fprintf(stderr,
                   "Q06 [send] expected at least 94 rounds; got %zu "
                   "(trace_entries=%zu)\n",
                   chk.rounds, trace.size());
      return 55; // at least 94 rounds with a 16-packet window
    }

    // FM06-R3 self-checks: deterministic traces and bad samples, each
    // reported with its reason. The legal sample is 0,16,32,...,1488,1500
    // (94 intervals, 95 points).
    {
      std::vector<std::size_t> legal;
      legal.push_back(0);
      for (std::size_t v = 16; v < total; v += 16)
        legal.push_back(v);
      legal.push_back(total);
      const q06_send_check legal_chk =
          q06_check_send_trace(legal, total, 16, 0);
      std::fprintf(stderr,
                   "Q06 [send-selfcheck] sample=legal-16-step points=%zu "
                   "rounds=%zu max_step=%zu ok=%d reason='%s' "
                   "expected=(ok=1 rounds=94)\n",
                   legal.size(), legal_chk.rounds, legal_chk.max_step,
                   legal_chk.ok ? 1 : 0, legal_chk.reason);
      if (!legal_chk.ok || legal_chk.rounds != 94)
        return 60;
      // Single error sample: only the second point changed to 17. The trace
      // 0,17,32,... is still increasing and ends at 1500; it must be rejected
      // only because the first step exceeds the window.
      std::vector<std::size_t> step17 = legal;
      step17[1] = 17;
      const q06_send_check chk17 =
          q06_check_send_trace(step17, total, 16, 0);
      std::fprintf(stderr,
                   "Q06 [send-selfcheck] sample=step-17 points=%zu ok=%d "
                   "reason='%s' bad_index=%ld expected=(ok=0 reason=step "
                   "exceeds window bad_index=1)\n",
                   step17.size(), chk17.ok ? 1 : 0, chk17.reason,
                   chk17.bad_index == static_cast<std::size_t>(-1)
                       ? -1
                       : static_cast<long>(chk17.bad_index));
      if (chk17.ok || std::string_view(chk17.reason) != "step exceeds window" ||
          chk17.bad_index != 1)
        return 56;
      // Duplicate step (0,0,...).
      std::vector<std::size_t> dup_step = legal;
      dup_step.insert(dup_step.begin() + 1, 0);
      const q06_send_check chk_dup =
          q06_check_send_trace(dup_step, total, 16, 0);
      std::fprintf(stderr,
                   "Q06 [send-selfcheck] sample=dup-step-0 ok=%d reason='%s' "
                   "bad_index=%ld expected=(ok=0 reason=non-increasing step "
                   "bad_index=1)\n",
                   chk_dup.ok ? 1 : 0, chk_dup.reason,
                   chk_dup.bad_index == static_cast<std::size_t>(-1)
                       ? -1
                       : static_cast<long>(chk_dup.bad_index));
      if (chk_dup.ok || std::string_view(chk_dup.reason) != "non-increasing step" ||
          chk_dup.bad_index != 1)
        return 57;
      // Wrong endpoint.
      std::vector<std::size_t> bad_end = legal;
      bad_end.back() = total - 1;
      const q06_send_check chk_end =
          q06_check_send_trace(bad_end, total, 16, 0);
      std::fprintf(stderr,
                   "Q06 [send-selfcheck] sample=bad-end ok=%d reason='%s' "
                   "expected=(ok=0 reason=wrong endpoint)\n",
                   chk_end.ok ? 1 : 0, chk_end.reason);
      if (chk_end.ok || std::string_view(chk_end.reason) != "wrong endpoint")
        return 58;
      // Callback ran at initiation.
      const q06_send_check chk_init =
          q06_check_send_trace(legal, total, 16, 1);
      std::fprintf(stderr,
                   "Q06 [send-selfcheck] sample=calls-after-initiate-1 ok=%d "
                   "reason='%s' expected=(ok=0 reason=callback ran at "
                   "initiation)\n",
                   chk_init.ok ? 1 : 0, chk_init.reason);
      if (chk_init.ok ||
          std::string_view(chk_init.reason) != "callback ran at initiation")
        return 61;
      // Equal-length swap 10/11 on the packet decode validator.
      auto swapped = decoded;
      std::swap(swapped[10], swapped[11]); // same length, wrong order
      const std::size_t swap_first = q06_first_bad_packet(swapped);
      std::fprintf(stderr,
                   "Q06 [send-selfcheck] sample=swap-10-11 expected=10 "
                   "actual=%ld\n",
                   swap_first == static_cast<std::size_t>(-1)
                       ? -1
                       : static_cast<long>(swap_first));
      if (swap_first != 10)
        return 59;
    }
  }

  return 0;
}

struct q07_resource {
  static inline int alive = 0;
  q07_resource() { ++alive; }
  ~q07_resource() { --alive; }
};

// ---- Q07 ----
// FQ05: second round suspended, then destroy the context. First item stays
// committed, tail is not committed, outer callback 0, all allocations
// balanced and the captured resource released once. Single-threaded; a
// posted stop action (after condition sees total==1) calls io.stop(); a
// bounded watchdog timer marks failure if the stop action never runs.
int run_q07() {
  using mmsg_test::allocation_log;
  using mmsg_test::tracking_allocator;
  const udp::endpoint loopback(asio::ip::address_v4::loopback(), 0);

  state st;
  allocation_log log;
  std::array<std::array<char, 4>, 2> storage{};
  std::array<recv_desc, 2> rx{};
  rx[0].buffers = asio::buffer(storage[0]);
  rx[1].buffers = asio::buffer(storage[1]);
  rx[1].bytes_transferred = 555;
  rx[1].flags = 66;
  rx[1].source = udp::endpoint(asio::ip::address_v4::loopback(), 9);
  const auto sent1 = rx[1].source;

  udp::endpoint expected_source{};
  bool stop_action_ran = false;
  bool watchdog_fired = false;
  bool first_committed_at_stop = false;
  bool inflight_at_stop = false;
  bool no_callback_at_stop = false;

  {
    asio::io_context io;
    socket_t sender(io, loopback);
    socket_t receiver(io, loopback);
    udp_mmsg_view rv(receiver);

    // Pre-queue exactly one packet.
    const std::array<char, 1> p1{'a'};
    expected_source = sender.local_endpoint();
    sender.send_to(asio::buffer(p1), receiver.local_endpoint());

    auto res = std::make_shared<q07_resource>();
    struct q07_handler {
      state* st;
      std::shared_ptr<q07_resource> r;
      void operator()(asio::error_code ec, std::size_t n) const {
        ++st->calls;
        st->ec = ec;
        st->count = n;
      }
    };

    bool posted = false;
    auto cond = [&](const asio::error_code&, std::size_t total) -> std::size_t {
      if (total == 1 && !posted) {
        posted = true;
        asio::post(io, [&] {
          // The state machine has already committed the first item and
          // initiated the second round (suspended) before this runs.
          first_committed_at_stop = (rx[0].bytes_transferred == 1 &&
                                     storage[0][0] == 'a');
          inflight_at_stop = (log.alive > 0);
          no_callback_at_stop = (st.calls == 0);
          stop_action_ran = true;
          io.stop();
        });
      }
      return 1;
    };

    // Bounded watchdog: if the stop action never runs, fail and stop.
    asio::steady_timer watchdog(io, 2000ms);
    watchdog.async_wait([&](asio::error_code ec) {
      if (!ec && !stop_action_ran) {
        watchdog_fired = true;
        io.stop();
      }
    });

    auto bound = asio::bind_allocator(
        tracking_allocator<char>{&log}, q07_handler{&st, res});
    asio::async_recvmmsg_from(rv, rx, cond, bound);
    res.reset(); // only the handler owns the resource now

    if (st.calls != 0)
      return 1;

    io.run(); // single-threaded; returns when the stop action or watchdog stops

    if (watchdog_fired)
      return 2;
    if (!stop_action_ran)
      return 3;
    if (st.calls != 0)
      return 4;
    if (!first_committed_at_stop)
      return 5;
    if (!inflight_at_stop)
      return 6; // no in-flight op at stop -> second round not initiated
    if (!no_callback_at_stop)
      return 7;
    // Do not restart; exit the inner scope with the second round pending.
  }

  // Outside the inner scope (context destroyed): no callback, first item kept,
  // tail untouched, resource released once, allocations balanced.
  if (st.calls != 0)
    return 8;
  if (q07_resource::alive != 0)
    return 9;
  if (rx[0].bytes_transferred != 1 || storage[0][0] != 'a')
    return 10;
  if (rx[0].source != expected_source)
    return 11; // first item source must be the sender's endpoint
  if (rx[1].bytes_transferred != 555 || rx[1].flags != 66 ||
      rx[1].source != sent1)
    return 12;
  if (log.events.empty())
    return 13;
  if (log.alive != 0)
    return 14;
  for (const auto& e : log.events)
    if (!e.freed)
      return 15;

  return 0;
}

// ---- Q08 ----
// Inline immediate executor with depth counter: per-round limit 1, 2048 small
// packets; inline depth does not grow with the batch; one outer completion;
// the receiver drains in parallel.
// FM07: executor that faithfully forwards to a single-threaded io_context
// executor (blocking.possibly, so execute() may run inline when already inside
// a handler). Shared counters distinguish execute() calls, inline executions
// and nesting depth. The input/output probe proves inline actually happens
// before the composed send is measured.
struct depth_counters {
  int execute_calls = 0;
  int inline_calls = 0;
  int invocations = 0;
  int depth = 0;
  int max_depth = 0;
  void reset() {
    execute_calls = 0;
    inline_calls = 0;
    invocations = 0;
    depth = 0;
    max_depth = 0;
  }
};

struct depth_executor {
  asio::io_context::executor_type base;
  depth_counters* c = nullptr;

  using executor_type = depth_executor;

  depth_executor(asio::io_context::executor_type b, depth_counters* cc)
      : base(b), c(cc) {}

  template <class F>
  void execute(F&& f) const {
    ++c->execute_calls;
    const int before = c->invocations;
    struct guard {
      depth_counters* c;
      explicit guard(depth_counters* cc) : c(cc) {
        ++c->invocations;
        ++c->depth;
        if (c->depth > c->max_depth)
          c->max_depth = c->depth;
      }
      ~guard() { --c->depth; }
    };
    auto b = base;
    depth_counters* cc = c;
    b.execute([cc, fn = std::forward<F>(f)]() mutable {
      guard g(cc);
      fn();
    });
    if (c->invocations != before)
      ++c->inline_calls;
  }

  // Faithfully forward the actual properties of the underlying io_context
  // executor (blocking.possibly, relationship.fork, outstanding_work.tracked).
  asio::execution_context& query(asio::execution::context_t) const noexcept {
    return asio::query(base, asio::execution::context);
  }
  asio::execution::blocking_t query(asio::execution::blocking_t) const noexcept {
    return asio::query(base, asio::execution::blocking);
  }
  asio::execution::relationship_t query(
      asio::execution::relationship_t) const noexcept {
    return asio::query(base, asio::execution::relationship);
  }
  asio::execution::outstanding_work_t query(
      asio::execution::outstanding_work_t) const noexcept {
    return asio::query(base, asio::execution::outstanding_work);
  }
  template <class Allocator>
  asio::execution::allocator_t<Allocator> query(
      const asio::execution::allocator_t<Allocator>& a) const noexcept {
    return asio::query(base, a);
  }

  bool operator==(const depth_executor& o) const noexcept {
    return base == o.base;
  }
  bool operator!=(const depth_executor& o) const noexcept {
    return base != o.base;
  }
};

// Validator for the Q08 operation phase: the executor must have been used and
// must have inlined at least once; depth must stay in [1, 8] and return to 0.
bool q08_probe_ok(const depth_counters& c) noexcept {
  return c.execute_calls > 0 && c.inline_calls > 0 && c.max_depth >= 1 &&
         c.max_depth <= 8 && c.depth == 0;
}

int run_q08() {
  asio::io_context io;
  const udp::endpoint loopback(asio::ip::address_v4::loopback(), 0);
  socket_t sender(io, loopback);
  socket_t receiver(io, loopback);
  udp_mmsg_view sv(sender);

  constexpr std::size_t total = 2048;
  std::vector<std::array<char, 1>> payloads(total);
  std::vector<send_desc> tx(total);
  for (std::size_t i = 0; i < total; ++i) {
    payloads[i][0] = static_cast<char>(i & 0x7f);
    tx[i].buffers = asio::buffer(payloads[i]);
    tx[i].destination = receiver.local_endpoint();
  }

  depth_counters counters;
  depth_executor dex(io.get_executor(), &counters);

  // ---- Probe: prove the executor can inline while inside an io handler ----
  {
    bool probe_ran = false;
    asio::dispatch(io, [&] {
      asio::dispatch(dex, [&] { probe_ran = true; });
    });
    io.run();
    std::fprintf(stderr,
                 "Q08 [probe-before-reset] ran=%d execute_calls=%d "
                 "inline_calls=%d max_depth=%d depth=%d expected=(1,>0,>0,"
                 "1..8,0)\n",
                 probe_ran ? 1 : 0, counters.execute_calls,
                 counters.inline_calls, counters.max_depth, counters.depth);
    if (!probe_ran)
      return 10;
    if (counters.execute_calls == 0 || counters.inline_calls == 0)
      return 11; // executor did not inline -> precondition failure
    if (counters.max_depth < 1 || counters.max_depth > 8)
      return 12;
    if (counters.depth != 0)
      return 13;
    io.restart();
  }
  counters.reset();

  std::vector<std::size_t> cond_totals;
  state st;
  auto bound = asio::bind_immediate_executor(
      dex, [&](asio::error_code ec, std::size_t n) {
        ++st.calls;
        st.ec = ec;
        st.count = n;
      });

  // FM05 follow-up: start the receive thread and wait for ready before
  // dispatching the composed send; join explicitly after io.run() returns.
  constexpr auto drain_limit = 15s;
  drain_session session(receiver, total, drain_limit);
  std::string why;
  if (!session.wait_ready(std::chrono::milliseconds(2000), &why)) {
    session.request_stop_and_join();
    const drain_result& failed = session.result();
    std::fprintf(stderr,
                 "Q08 [drain] ready failed: %s; snapshot: ready=%d joined=%d "
                 "exited=%d stopped=%d received=%zu\n",
                 why.c_str(), failed.ready ? 1 : 0, failed.joined ? 1 : 0,
                 failed.exited ? 1 : 0, failed.stopped ? 1 : 0,
                 failed.received);
    return 30;
  }
  std::fprintf(stderr, "Q08 [drain] ready\n");
  const auto drain_deadline = std::chrono::steady_clock::now() + drain_limit;
  auto cond = [&](const asio::error_code& ec, std::size_t seen) -> std::size_t {
    cond_totals.push_back(seen);
    constexpr std::size_t drain_window = 32;
    if (ec || seen == total)
      return 0;
    // Check drain progress between windows while preserving single-item rounds.
    if (seen % drain_window == 0 && !session.wait_received(seen, drain_deadline))
      return 0;
    return 1;
  };

  // Initiate the composed send from inside an io handler, explicitly bound
  // to the depth executor; per-round limit 1.
  try {
    asio::dispatch(io, [&] { asio::async_sendmmsg_to(sv, tx, cond, bound); });
    std::fprintf(stderr, "Q08 [drain] dispatched\n");
    io.run();
  } catch (...) {
    session.request_stop_and_join();
    throw;
  }
  session.join();
  const drain_result& drained = session.result();
  std::fprintf(stderr,
               "Q08 [drain] after join: received=%zu complete=%d timed_out=%d "
               "errors=%zu stopped=%d exception=%d ready=%d joined=%d "
               "exited=%d missing=%zu\n",
               drained.received, drained.complete ? 1 : 0,
               drained.timed_out ? 1 : 0, drained.errors,
               drained.stopped ? 1 : 0, drained.exception ? 1 : 0,
               drained.ready ? 1 : 0, drained.joined ? 1 : 0,
               drained.exited ? 1 : 0, total - drained.received);
  if (!drained.ready || !drained.complete || !drained.joined ||
      !drained.exited || drained.stopped || drained.exception ||
      drained.timed_out || drained.errors != 0 || drained.received != total) {
    std::fprintf(stderr,
                 "Q08 [drain] thread state rejected: expected ready=complete="
                 "joined=exited=1 stopped=exception=timed_out=errors=0 "
                 "received=%zu; got ready=%d complete=%d joined=%d exited=%d "
                 "stopped=%d exception=%d timed_out=%d errors=%zu "
                 "received=%zu missing=%zu (%s)\n",
                 total, drained.ready ? 1 : 0, drained.complete ? 1 : 0,
                 drained.joined ? 1 : 0, drained.exited ? 1 : 0,
                 drained.stopped ? 1 : 0, drained.exception ? 1 : 0,
                 drained.timed_out ? 1 : 0, drained.errors, drained.received,
                 total - drained.received, drained.error_text.c_str());
    return 31;
  }

  // ---- FM07-R2 operation-phase diagnostics (after join; never inside the
  // counter callbacks). ----
  std::size_t first_bad_step = static_cast<std::size_t>(-1);
  for (std::size_t i = 1; i < cond_totals.size(); ++i) {
    if (cond_totals[i] != cond_totals[i - 1] + 1) {
      first_bad_step = i;
      break;
    }
  }
  const bool probe_ok = q08_probe_ok(counters);
  std::fprintf(stderr,
               "Q08 [operation] execute_calls=%d inline_calls=%d max_depth=%d "
               "depth=%d probe_ok=%d cond_trace_size=%zu cond_first=%zu "
               "cond_last=%zu first_bad_step=%ld calls=%d ec=%s n=%zu "
               "expected_n=%zu drained_received=%zu drained_complete=%d\n",
               counters.execute_calls, counters.inline_calls,
               counters.max_depth, counters.depth, probe_ok ? 1 : 0,
               cond_totals.size(),
               cond_totals.empty() ? 0 : cond_totals.front(),
               cond_totals.empty() ? 0 : cond_totals.back(),
               first_bad_step == static_cast<std::size_t>(-1)
                   ? -1
                   : static_cast<long>(first_bad_step),
               st.calls, mmsg_test::ec_text(st.ec).c_str(), st.count, total,
               drained.received, drained.complete ? 1 : 0);

  // Validator self-checks: zero execution and depth 9 must be rejected, a
  // legal sample accepted; print each verdict.
  {
    depth_counters zero{};
    zero.depth = 0;
    const bool zero_ok = q08_probe_ok(zero);
    std::fprintf(stderr,
                 "Q08 [selfcheck] sample=zero-execute execute_calls=%d "
                 "inline_calls=%d max_depth=%d depth=%d accepted=%d "
                 "expected=0\n",
                 zero.execute_calls, zero.inline_calls, zero.max_depth,
                 zero.depth, zero_ok ? 1 : 0);
    if (zero_ok)
      return 20;
    depth_counters too_deep{};
    too_deep.execute_calls = 1;
    too_deep.inline_calls = 1;
    too_deep.max_depth = 9;
    const bool deep_ok = q08_probe_ok(too_deep);
    std::fprintf(stderr,
                 "Q08 [selfcheck] sample=depth-9 execute_calls=%d "
                 "inline_calls=%d max_depth=%d depth=%d accepted=%d "
                 "expected=0\n",
                 too_deep.execute_calls, too_deep.inline_calls,
                 too_deep.max_depth, too_deep.depth, deep_ok ? 1 : 0);
    if (deep_ok)
      return 21;
    depth_counters good{};
    good.execute_calls = 1;
    good.inline_calls = 1;
    good.max_depth = 1;
    const bool good_ok = q08_probe_ok(good);
    std::fprintf(stderr,
                 "Q08 [selfcheck] sample=good execute_calls=%d "
                 "inline_calls=%d max_depth=%d depth=%d accepted=%d "
                 "expected=1\n",
                 good.execute_calls, good.inline_calls, good.max_depth,
                 good.depth, good_ok ? 1 : 0);
    if (!good_ok)
      return 22;
  }

  if (st.calls != 1 || st.ec || st.count != total) {
    std::fprintf(stderr,
                 "Q08 [operation] final rejected: expected calls=1 ec=ok "
                 "n=%zu; got calls=%d ec=%s n=%zu\n",
                 total, st.calls, mmsg_test::ec_text(st.ec).c_str(), st.count);
    return 1;
  }
  if (!drained.complete || drained.timed_out || drained.errors != 0 ||
      drained.received != total) {
    std::fprintf(stderr,
                 "Q08 [operation] drain rejected: complete=%d timed_out=%d "
                 "errors=%zu received=%zu expected=%zu\n",
                 drained.complete ? 1 : 0, drained.timed_out ? 1 : 0,
                 drained.errors, drained.received, total);
    return 2;
  }

  // Operation phase must have used the executor and inlined; depth bounded.
  if (counters.execute_calls == 0 || counters.inline_calls == 0) {
    std::fprintf(stderr,
                 "Q08 [operation] immediate path bypassed: execute_calls=%d "
                 "inline_calls=%d expected both > 0\n",
                 counters.execute_calls, counters.inline_calls);
    return 3; // immediate path bypassed -> precondition failure
  }
  if (!q08_probe_ok(counters)) {
    std::fprintf(stderr,
                 "Q08 [operation] probe rejected: execute_calls=%d "
                 "inline_calls=%d max_depth=%d depth=%d\n",
                 counters.execute_calls, counters.inline_calls,
                 counters.max_depth, counters.depth);
    return 4;
  }
  if (counters.max_depth < 1 || counters.max_depth > 8 || counters.depth != 0) {
    std::fprintf(stderr,
                 "Q08 [operation] depth rejected: max_depth=%d depth=%d "
                 "expected max_depth in [1,8] depth=0\n",
                 counters.max_depth, counters.depth);
    return 5;
  }

  // Condition trace: 0..total-1 stepping by 1, each round one packet.
  if (cond_totals.size() < 2 || cond_totals.front() != 0) {
    std::fprintf(stderr,
                 "Q08 [operation] condition trace rejected: size=%zu first=%zu "
                 "expected size>=2 first=0\n",
                 cond_totals.size(),
                 cond_totals.empty() ? 0 : cond_totals.front());
    return 6;
  }
  if (first_bad_step != static_cast<std::size_t>(-1)) {
    std::fprintf(stderr,
                 "Q08 [operation] condition trace step mismatch at index %ld: "
                 "got %zu after %zu\n",
                 static_cast<long>(first_bad_step),
                 cond_totals[first_bad_step],
                 cond_totals[first_bad_step - 1]);
    return 7;
  }
  if (cond_totals.back() != total - 1) {
    std::fprintf(stderr,
                 "Q08 [operation] condition trace end=%zu expected=%zu\n",
                 cond_totals.back(), total - 1);
    return 8;
  }

  return 0;
}

} // namespace

int main(int argc, char** argv) {
  if (argc != 2)
    return 2;
  const std::string_view id(argv[1]);
  if (id == "Q01")
    return run_q01();
  if (id == "Q02")
    return run_q02();
  if (id == "Q03")
    return run_q03();
  if (id == "Q04")
    return run_q04();
  if (id == "Q05")
    return run_q05();
  if (id == "FM05")
    return run_fm05();
  if (id == "Q06")
    return run_q06();
  if (id == "Q07")
    return run_q07();
  if (id == "Q08")
    return run_q08();
  return 1;
}
