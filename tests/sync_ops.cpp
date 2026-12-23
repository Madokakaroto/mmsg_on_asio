#include <mmsg/detail/mmsg_ops.hpp>
#include <mmsg/detail/socket_service_bridge.hpp>
#include "support.hpp"
#include <asio/any_io_executor.hpp>
#include <asio/buffer.hpp>
#include <asio/io_context.hpp>
#include <asio/ip/udp.hpp>
#include <array>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <string_view>
#include <thread>
#include <vector>

namespace {

using asio::ip::udp;
using asio::mmsg::detail::batch_result;
using asio::mmsg::detail::ensure_native;
using asio::mmsg::detail::kind;
using asio::mmsg::detail::native_impl;
using asio::mmsg::detail::native_service;
using asio::mmsg::detail::small_mmsg_list;
using asio::mmsg::detail::socket_probe;
using asio::mmsg::detail::sync_some;
using asio::mmsg::detail::wait_ready;
using socket_t = asio::basic_datagram_socket<udp, asio::any_io_executor>;

template <class S>
auto& obj_of(S& s) {
  return socket_probe<udp, asio::any_io_executor>::object(s);
}

// S01: ensure_native leaves the user-visible non_blocking() unchanged.
int run_s01() {
  asio::io_context io;
  const udp::endpoint loopback(asio::ip::address_v4::loopback(), 0);
  socket_t s(io, loopback);

  auto& obj = obj_of(s);
  auto& svc = obj.get_service();
  auto& impl = obj.get_implementation();

  const bool before = s.non_blocking();
  asio::error_code ec;
  ensure_native(svc, impl, ec);
  if (ec)
    return 1;
  if (s.non_blocking() != before)
    return 2;

  // Repeated calls remain valid.
  ensure_native(svc, impl, ec);
  if (ec)
    return 3;
  if (s.non_blocking() != before)
    return 4;

#if defined(ASIO_MMSG_BACKEND_IOCP)
  // Windows internal non-blocking is enabled after the first call.
  if ((impl.state_ & asio::detail::socket_ops::non_blocking) == 0)
    return 5;
#endif

  return 0;
}

// S02: wait_ready succeeds on a readable/writable socket and reports
// bad_descriptor for an invalid handle.
int run_s02() {
  asio::io_context io;
  const udp::endpoint loopback(asio::ip::address_v4::loopback(), 0);
  socket_t sender(io, loopback);
  socket_t receiver(io, loopback);
  auto& sender_impl = obj_of(sender).get_implementation();
  auto& receiver_impl = obj_of(receiver).get_implementation();

  // Writable socket is ready immediately.
  {
    asio::error_code ec;
    wait_ready<kind::send_to>(sender_impl.socket_, sender_impl.state_, ec);
    if (ec)
      return 1;
  }

  // Pre-feed one datagram; the reading socket is then ready.
  const std::array<char, 2> payload{'h', 'i'};
  sender.send_to(asio::buffer(payload), receiver.local_endpoint());
  {
    asio::error_code ec;
    wait_ready<kind::recv_from>(receiver_impl.socket_, receiver_impl.state_,
                                ec);
    if (ec)
      return 2;
  }

  // Invalid handle reports bad_descriptor.
  {
    asio::error_code ec;
    wait_ready<kind::recv_from>(asio::detail::invalid_socket, 0, ec);
    if (ec != asio::error::bad_descriptor)
      return 3;
  }

  return 0;
}

} // namespace

// S03 (S03-R2): observe the real batch attempts without timing.
// `s03_probe::buf` derives from asio::mutable_buffer and carries an external
// trace pointer; `s03_probe::msg` is the descriptor type used only by S03.
// The unqualified try_batch call inside sync_some finds the more specialized
// overload below through ADL on std::span<s03_probe::msg>; it forwards to the
// real implementation exactly once and records the attempt.
namespace s03_probe {

enum class first_try : int { pending = 0, blocked = 1, invalid = 2 };

inline const char* first_try_name(first_try f) noexcept {
  switch (f) {
    case first_try::pending:
      return "pending";
    case first_try::blocked:
      return "blocked";
    case first_try::invalid:
      return "invalid";
  }
  return "?";
}

struct trace {
  static constexpr std::size_t max_attempts = 8;
  std::size_t attempts = 0;  // total attempts observed (may exceed stored)
  std::size_t stored = 0;    // number actually stored in ecs/counts
  asio::error_code ecs[max_attempts]{};
  std::size_t counts[max_attempts]{};
  bool overflow = false;
  // Published atomically only on the very first attempt: pending -> blocked
  // (complete (would_block, 0)) or pending -> invalid (anything else).
  std::atomic<int> first_try_state{static_cast<int>(first_try::pending)};

  void record(const asio::error_code& ec, std::size_t count) noexcept {
    if (stored < max_attempts) {
      ecs[stored] = ec;
      counts[stored] = count;
      ++stored;
    } else {
      overflow = true;
    }
    ++attempts;
    if (attempts == 1) {
      const first_try state =
          (ec == asio::error::would_block && count == 0) ? first_try::blocked
                                                         : first_try::invalid;
      first_try_state.store(static_cast<int>(state),
                            std::memory_order_release);
    }
  }

  first_try first() const noexcept {
    return static_cast<first_try>(
        first_try_state.load(std::memory_order_acquire));
  }

  bool truncated() const noexcept { return overflow || attempts > stored; }
  bool has(std::size_t i) const noexcept { return i < max_attempts && i < stored; }
  const asio::error_code& ec_at(std::size_t i) const noexcept {
    static const asio::error_code empty{};
    return has(i) ? ecs[i] : empty;
  }
  std::size_t count_at(std::size_t i) const noexcept {
    return has(i) ? counts[i] : 0;
  }
};

struct buf : asio::mutable_buffer {
  trace* trace_ptr = nullptr;
};

using msg = asio::mmsg::recv_from_message<udp::endpoint, std::array<buf, 1>>;

// Validator for the observed attempt sequence (all bound-checked; overflow or
// truncation always rejects): a single successful attempt (pre-queued
// control), a single would_block attempt (user non-blocking control), or an
// empty would_block attempt followed later by one successful 1-packet attempt
// (blocking wait branch).
inline bool single_attempt_ok(const trace& t, const asio::error_code& expected,
                              std::size_t expected_count) {
  if (t.overflow || t.truncated())
    return false;
  if (t.attempts != 1 || t.stored != 1 || !t.has(0))
    return false;
  return t.ec_at(0) == expected && t.count_at(0) == expected_count;
}

inline bool wait_branch_ok(const trace& t) {
  if (t.overflow || t.truncated())
    return false;
  if (t.attempts < 2 || t.stored != t.attempts)
    return false;
  if (t.first() != first_try::blocked)
    return false;
  if (!t.has(0) || t.ec_at(0) != asio::error::would_block ||
      t.count_at(0) != 0)
    return false;
  for (std::size_t i = 1; i + 1 < t.attempts; ++i) {
    if (!t.has(i))
      return false;
    if (t.ec_at(i) != asio::error::would_block || t.count_at(i) != 0)
      return false;
  }
  return t.has(t.attempts - 1) && t.ec_at(t.attempts - 1) == asio::error_code() &&
         t.count_at(t.attempts - 1) == 1;
}

// Safe trace printer: checks every index against `stored` before reading.
inline void dump_trace(const char* scenario, const trace& t) {
  std::fprintf(stderr,
               "S03 [%s] attempts=%zu stored=%zu overflow=%d truncated=%d "
               "first_try=%s\n",
               scenario, t.attempts, t.stored, t.overflow ? 1 : 0,
               t.truncated() ? 1 : 0, first_try_name(t.first()));
  for (std::size_t i = 0; i < t.stored; ++i)
    std::fprintf(stderr, "S03 [%s]   attempt[%zu]=(%s,%zu)\n", scenario, i,
                 mmsg_test::ec_text(t.ec_at(i)).c_str(), t.count_at(i));
  if (t.truncated())
    std::fprintf(stderr,
                 "S03 [%s]   trace truncated: attempts=%zu stored=%zu\n",
                 scenario, t.attempts, t.stored);
}

} // namespace s03_probe

namespace asio::mmsg::detail {

// More specialized than detail::try_batch<K, M>: exact std::span<s03_probe::msg>
// parameter. Records the attempt, calls the real implementation once, and
// returns its result unchanged.
template <kind K>
outcome try_batch(asio::detail::socket_type s, std::span<s03_probe::msg> msgs,
                  small_mmsg_list& list, batch_result<K>& out) noexcept {
  outcome res = try_batch<K, s03_probe::msg>(s, msgs, list, out);
  if (!msgs.empty() && msgs[0].buffers[0].trace_ptr != nullptr)
    msgs[0].buffers[0].trace_ptr->record(res.ec, res.count);
  return res;
}

} // namespace asio::mmsg::detail

namespace {

// S03: sync_some user non-blocking empty read, blocking early return with one
// of 32 slots, and a delayed sender waking the wait branch.
int run_s03() {
  using s03_probe::first_try;
  // Validator self-check: bad attempt sequences must be rejected through the
  // same diagnostic/verdict functions, and no index may run out of bounds.
  auto self_check = [](const char* sample, bool expect_accept, bool accepted) {
    std::fprintf(stderr,
                 "S03 [selfcheck] sample=%s expected=%s actual=%s\n", sample,
                 expect_accept ? "accept" : "reject",
                 accepted ? "accept" : "reject");
    return accepted == expect_accept;
  };
  {
    // 0 records: nothing accepted.
    s03_probe::trace empty;
    if (!self_check("zero-records single_attempt_ok(would_block,0)", false,
                    s03_probe::single_attempt_ok(empty,
                                                 asio::error::would_block, 0)))
      return 90;
    if (!self_check("zero-records wait_branch_ok", false,
                    s03_probe::wait_branch_ok(empty)))
      return 91;
    // Safe accessors on an empty trace.
    (void)empty.ec_at(0);
    (void)empty.count_at(0);
    // Valid single attempts.
    s03_probe::trace ok_pre;
    ok_pre.record(asio::error_code(), 1);
    if (!self_check("single (ok,1)", true,
                    s03_probe::single_attempt_ok(ok_pre, asio::error_code(), 1)))
      return 92;
    s03_probe::trace ok_nb;
    ok_nb.record(asio::error::would_block, 0);
    if (!self_check("single (would_block,0)", true,
                    s03_probe::single_attempt_ok(ok_nb,
                                                 asio::error::would_block, 0)))
      return 93;
    // Valid wait branch: would_block,0 then ok,1.
    s03_probe::trace ok_wait;
    ok_wait.record(asio::error::would_block, 0);
    ok_wait.record(asio::error_code(), 1);
    if (!self_check("wait-branch (would_block,0)->(ok,1)", true,
                    s03_probe::wait_branch_ok(ok_wait)))
      return 94;
    // First attempt succeeded, later attempt blocked: must NOT be accepted as
    // a wait branch (first attempt was not blocked).
    s03_probe::trace first_ok_then_block;
    first_ok_then_block.record(asio::error_code(), 1);
    first_ok_then_block.record(asio::error::would_block, 0);
    if (!self_check("first-success-then-block", false,
                    s03_probe::wait_branch_ok(first_ok_then_block)))
      return 95;
    // (would_block, 1) is not a complete empty would_block: first_try invalid.
    s03_probe::trace wb_one;
    wb_one.record(asio::error::would_block, 1);
    if (!self_check("first (would_block,1)", false,
                    s03_probe::single_attempt_ok(wb_one,
                                                 asio::error::would_block, 0)))
      return 96;
    if (!self_check("first (would_block,1) wait_branch", false,
                    s03_probe::wait_branch_ok(wb_one)))
      return 97;
    // 9 consecutive records: overflow/truncation must reject without OOB.
    s03_probe::trace nine;
    for (int i = 0; i < 9; ++i) {
      if (i == 0)
        nine.record(asio::error::would_block, 0);
      else if (i == 8)
        nine.record(asio::error_code(), 1);
      else
        nine.record(asio::error::would_block, 0);
    }
    if (!self_check("nine-records overflow flag", true,
                    nine.overflow && nine.truncated() &&
                        nine.attempts == 9 && nine.stored == 8))
      return 98;
    if (!self_check("nine-records wait_branch_ok", false,
                    s03_probe::wait_branch_ok(nine)))
      return 99;
    if (!self_check("nine-records single_attempt_ok", false,
                    s03_probe::single_attempt_ok(nine,
                                                 asio::error::would_block, 0)))
      return 100;
    // Access at/after the stored bound is safe and empty.
    if (!self_check("nine-records bound-safe ec_at(8)", true,
                    nine.ec_at(8).value() == 0 && nine.count_at(8) == 0))
      return 101;
    s03_probe::dump_trace("selfcheck-nine", nine);
  }

  // User non-blocking empty read reports would_block; the real attempt ran
  // exactly once (no retry).
  {
    asio::io_context io;
    const udp::endpoint loopback(asio::ip::address_v4::loopback(), 0);
    socket_t receiver(io, loopback);
    auto& obj = obj_of(receiver);
    auto& svc = obj.get_service();
    auto& impl = obj.get_implementation();
    receiver.non_blocking(true);

    std::array<char, 8> storage{};
    s03_probe::trace trace;
    std::array<s03_probe::msg, 1> msgs{};
    s03_probe::buf b(asio::mutable_buffer(storage.data(), storage.size()));
    b.trace_ptr = &trace;
    msgs[0].buffers = {b};
    asio::error_code ec;
    auto n = sync_some<kind::recv_from>(svc, impl, std::span<s03_probe::msg>(msgs), ec);
    s03_probe::dump_trace("nonblocking-empty", trace);
    std::fprintf(stderr,
                 "S03 [nonblocking-empty] n=%zu ec=%s expected=(0,would_block)\n",
                 n, mmsg_test::ec_text(ec).c_str());
    if (n != 0 || ec != asio::error::would_block) {
      std::fprintf(stderr,
                   "S03 [nonblocking-empty] result rejected: expected "
                   "(0, would_block) got (%zu, %s)\n",
                   n, mmsg_test::ec_text(ec).c_str());
      return 1;
    }
    if (msgs[0].bytes_transferred != 0) {
      std::fprintf(stderr,
                   "S03 [nonblocking-empty] metadata written: bytes=%zu "
                   "expected 0\n",
                   msgs[0].bytes_transferred);
      return 2;
    }
    if (!s03_probe::single_attempt_ok(trace, asio::error::would_block, 0)) {
      std::fprintf(stderr,
                   "S03 [nonblocking-empty] unexpected attempt trace: "
                   "expected single (would_block,0)\n");
      return 30;
    }
  }

  // Blocking mode: one queued datagram returns immediately from 32 slots
  // without waiting for the rest; the first attempt succeeds.
  {
    asio::io_context io;
    const udp::endpoint loopback(asio::ip::address_v4::loopback(), 0);
    socket_t sender(io, loopback);
    socket_t receiver(io, loopback);
    auto& obj = obj_of(receiver);
    auto& svc = obj.get_service();
    auto& impl = obj.get_implementation();

    const std::array<char, 3> payload{'o', 'n', 'e'};
    sender.send_to(asio::buffer(payload), receiver.local_endpoint());

    std::array<std::array<char, 8>, 32> storage{};
    s03_probe::trace trace;
    std::array<s03_probe::msg, 32> msgs{};
    for (std::size_t i = 0; i < msgs.size(); ++i) {
      s03_probe::buf b(asio::mutable_buffer(storage[i].data(),
                                            storage[i].size()));
      b.trace_ptr = &trace;
      msgs[i].buffers = {b};
    }

    asio::error_code ec;
    auto n = sync_some<kind::recv_from>(svc, impl, std::span<s03_probe::msg>(msgs), ec);
    s03_probe::dump_trace("pre-queued", trace);
    std::fprintf(stderr, "S03 [pre-queued] n=%zu ec=%s expected=(1,ok)\n", n,
                 mmsg_test::ec_text(ec).c_str());
    if (ec || n != 1) {
      std::fprintf(stderr,
                   "S03 [pre-queued] result rejected: expected (1, ok) got "
                   "(%zu, %s)\n",
                   n, mmsg_test::ec_text(ec).c_str());
      return 3;
    }
    if (msgs[0].bytes_transferred != 3 ||
        std::string_view(storage[0].data(), 3) != "one") {
      std::fprintf(stderr,
                   "S03 [pre-queued] slot 0 mismatch: bytes=%zu expected=3\n",
                   msgs[0].bytes_transferred);
      return 4;
    }
    // Slots after the completed prefix stay untouched.
    if (msgs[1].bytes_transferred != 0) {
      std::fprintf(stderr,
                   "S03 [pre-queued] slot 1 written: bytes=%zu expected=0\n",
                   msgs[1].bytes_transferred);
      return 5;
    }
    if (!s03_probe::single_attempt_ok(trace, asio::error_code(), 1)) {
      std::fprintf(stderr,
                   "S03 [pre-queued] expected single successful attempt\n");
      return 31;
    }
  }

  // Blocking mode: no data yet. The feeder waits (bounded) for the first real
  // attempt to publish `blocked`; only then does it send "wak" once. An
  // `invalid` first attempt ends the feeder without sending. sync_some waits
  // and retries.
  {
    asio::io_context io;
    const udp::endpoint loopback(asio::ip::address_v4::loopback(), 0);
    socket_t sender(io, loopback);
    socket_t receiver(io, loopback);
    auto& obj = obj_of(receiver);
    auto& svc = obj.get_service();
    auto& impl = obj.get_implementation();
    const auto dest = receiver.local_endpoint();
    const auto sender_ep = sender.local_endpoint();
    if (receiver.non_blocking()) {
      std::fprintf(stderr,
                   "S03 [wait-branch] precondition: receiver is non-blocking "
                   "expected=blocking\n");
      return 32;
    }

    // Two independent slot storage arrays (not shared).
    std::array<std::array<char, 8>, 2> storage{};
    s03_probe::trace trace;
    std::array<s03_probe::msg, 2> msgs{};
    for (std::size_t i = 0; i < msgs.size(); ++i) {
      s03_probe::buf b(asio::mutable_buffer(storage[i].data(),
                                            storage[i].size()));
      b.trace_ptr = &trace;
      msgs[i].buffers = {b};
    }

    std::atomic<bool> feeder_saw_marker{false};
    std::atomic<bool> feeder_timed_out{false};
    std::atomic<bool> feeder_invalid_first{false};
    std::atomic<bool> feeder_sent{false};
    std::atomic<int> feeder_ec_value{0};
    std::thread feeder([&] {
      const auto deadline =
          std::chrono::steady_clock::now() + std::chrono::milliseconds(2000);
      first_try state = first_try::pending;
      while (std::chrono::steady_clock::now() < deadline) {
        state = trace.first();
        if (state != first_try::pending)
          break;
        std::this_thread::yield();
      }
      if (state == first_try::pending) {
        feeder_timed_out.store(true, std::memory_order_release);
        return;
      }
      feeder_saw_marker.store(true, std::memory_order_release);
      if (state == first_try::invalid) {
        feeder_invalid_first.store(true, std::memory_order_release);
        return; // never send when the first attempt was not a clean block
      }
      const std::array<char, 3> payload{'w', 'a', 'k'};
      asio::error_code send_ec;
      const auto sent =
          sender.send_to(asio::buffer(payload), dest, 0, send_ec);
      feeder_ec_value.store(send_ec.value(), std::memory_order_release);
      if (!send_ec && sent == 3)
        feeder_sent.store(true, std::memory_order_release);
    });

    asio::error_code ec;
    auto n = sync_some<kind::recv_from>(svc, impl, std::span<s03_probe::msg>(msgs), ec);
    feeder.join();

    s03_probe::dump_trace("wait-branch", trace);
    std::fprintf(stderr,
                 "S03 [wait-branch] n=%zu ec=%s marker=%d invalid_first=%d "
                 "feeder_sent=%d feeder_timeout=%d source_port=%u "
                 "expected_sender_port=%u\n",
                 n, mmsg_test::ec_text(ec).c_str(),
                 feeder_saw_marker.load() ? 1 : 0,
                 feeder_invalid_first.load() ? 1 : 0,
                 feeder_sent.load() ? 1 : 0,
                 feeder_timed_out.load() ? 1 : 0, msgs[0].source.port(),
                 sender_ep.port());
    if (feeder_timed_out.load()) {
      std::fprintf(stderr,
                   "S03 [wait-branch] feeder timed out waiting for the first "
                   "attempt state (still pending)\n");
      return 33;
    }
    if (feeder_invalid_first.load()) {
      std::fprintf(stderr,
                   "S03 [wait-branch] first attempt was not a clean "
                   "(would_block,0): %s\n",
                   s03_probe::first_try_name(trace.first()));
      return 34;
    }
    if (!feeder_saw_marker.load() || !feeder_sent.load()) {
      std::fprintf(stderr,
                   "S03 [wait-branch] feeder did not send after blocked marker "
                   "(ec_value=%d)\n",
                   feeder_ec_value.load());
      return 34;
    }
    if (ec || n != 1) {
      std::fprintf(stderr,
                   "S03 [wait-branch] result rejected: expected (1, ok) got "
                   "(%zu, %s)\n",
                   n, mmsg_test::ec_text(ec).c_str());
      return 6;
    }
    if (msgs[0].bytes_transferred != 3 ||
        std::string_view(storage[0].data(), 3) != "wak") {
      std::fprintf(stderr,
                   "S03 [wait-branch] slot 0 mismatch: bytes=%zu expected=3\n",
                   msgs[0].bytes_transferred);
      return 7;
    }
    if (msgs[1].bytes_transferred != 0) {
      std::fprintf(stderr,
                   "S03 [wait-branch] slot 1 written: bytes=%zu expected=0\n",
                   msgs[1].bytes_transferred);
      return 9;
    }
    if (msgs[0].source != sender_ep) {
      std::fprintf(stderr,
                   "S03 [wait-branch] source port=%u expected=%u\n",
                   msgs[0].source.port(), sender_ep.port());
      return 8;
    }
    if (!s03_probe::wait_branch_ok(trace)) {
      std::fprintf(stderr,
                   "S03 [wait-branch] unexpected attempt trace (attempts=%zu "
                   "stored=%zu)\n",
                   trace.attempts, trace.stored);
      return 35;
    }
  }

  return 0;
}

} // namespace

int main(int argc, char** argv) {
  if (argc != 2)
    return 2;
  const std::string_view id(argv[1]);
  if (id == "S01")
    return run_s01();
  if (id == "S02")
    return run_s02();
  if (id == "S03")
    return run_s03();
  return 1;
}
