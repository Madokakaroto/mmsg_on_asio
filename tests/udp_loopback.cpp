#include <mmsg/mmsg.hpp>
#include "support.hpp"

#include <asio/any_io_executor.hpp>
#include <asio/bind_allocator.hpp>
#include <asio/bind_executor.hpp>
#include <asio/buffer.hpp>
#include <asio/io_context.hpp>
#include <asio/ip/udp.hpp>
#include <asio/steady_timer.hpp>
#include <asio/strand.hpp>
#include <array>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <memory>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

#if defined(ASIO_MMSG_BACKEND_IOCP)
# include <asio/detail/socket_ops.hpp>
# include <winsock2.h>
# include <mswsock.h>
#endif

namespace {

using asio::ip::udp;
using asio::mmsg::udp_mmsg_view;
using socket_t = asio::basic_datagram_socket<udp, asio::any_io_executor>;
using recv_desc = asio::mmsg::recv_from_message<udp::endpoint>;
using send_desc = asio::mmsg::send_to_message<udp::endpoint>;

struct state {
  int calls = 0;
  asio::error_code ec{};
  std::size_t count = 0;
};

struct captured {
  static inline int alive = 0;
  captured() { ++alive; }
  ~captured() { --alive; }
};

struct handler {
  state* st = nullptr;
  void operator()(asio::error_code ec, std::size_t n) const {
    ++st->calls;
    st->ec = ec;
    st->count = n;
  }
};

#if defined(ASIO_MMSG_BACKEND_IOCP)
// External observation record shared by every copy of the slot wrapper.
// `event` is an independent manual-reset event bound to the cancellation
// proxy's OVERLAPPED before the kernel submission (hEvent low bit 0), which
// lets WSAGetOverlappedResult(FALSE) succeed after the kernel completes the
// operation and before the IOCP completion packet is dequeued.
// FJ03 follow-up: the wait/query outcome values are copied into this record
// immediately after each call so they survive diagnostic logging; once the
// query has run the proxy is never dereferenced again.
struct slot_observation {
  HANDLE event = nullptr;
  OVERLAPPED* address = nullptr;
  int emplaces = 0;
  DWORD initial_wait = 0xFFFFFFFFu; // WaitForSingleObject(event, 0) before send
  DWORD initial_error = 0;          // GetLastError() if initial wait failed
  DWORD wait_result = 0xFFFFFFFFu;  // WaitForSingleObject(event, 2000)
  DWORD last_error = 0;             // GetLastError() after WAIT_FAILED
  bool queried = false;             // WSAGetOverlappedResult was called
  BOOL query_ok = FALSE;            // its return value
  DWORD bytes = 0;                  // bytes reported by the query
  DWORD flags = 0;                  // flags output of the query
  int wsa_error = 0;                // WSAGetLastError() when the query failed
};

// Pure verdict over a recorded slot0 observation: the wait must have returned
// WAIT_OBJECT_0, the query must have run and succeeded, and the reported byte
// count must equal `expected_bytes`. Used both by wait_slot0_success and by
// the synthetic self-check.
inline bool slot0_record_ok(const slot_observation& obs,
                            DWORD expected_bytes) noexcept {
  if (obs.wait_result != WAIT_OBJECT_0)
    return false;
  if (!obs.queried || !obs.query_ok)
    return false;
  return obs.bytes == expected_bytes;
}

// Human-readable name for a wait result (debug text only; never used for the
// verdict).
inline const char* slot0_wait_name(DWORD wait) noexcept {
  if (wait == WAIT_OBJECT_0)
    return "WAIT_OBJECT_0";
  if (wait == WAIT_TIMEOUT)
    return "WAIT_TIMEOUT";
  if (wait == WAIT_FAILED)
    return "WAIT_FAILED";
  return "OTHER";
}

// Read-only record printer shared by every Slot-0 scenario (J07 slot0-destroy,
// J09 slot0-dispatch, J09 slot0-reopen). It only reads the already-copied
// fields; it never touches the proxy or performs I/O.
inline void dump_slot0_record(const char* scenario, const char* step,
                              DWORD expected_bytes, int calls,
                              const slot_observation& obs) {
  std::fprintf(stderr,
               "slot0 [%s:%s] expected_bytes=%lu calls=%d emplaces=%d "
               "address=%p initial_wait=%s(%lu) initial_error=%lu "
               "wait_result=%s(%lu) last_error=%lu queried=%d query_ok=%d "
               "bytes=%lu flags=%lu wsa_error=%d verdict=%d\n",
               scenario, step, static_cast<unsigned long>(expected_bytes),
               calls, obs.emplaces, static_cast<void*>(obs.address),
               slot0_wait_name(obs.initial_wait),
               static_cast<unsigned long>(obs.initial_wait),
               static_cast<unsigned long>(obs.initial_error),
               slot0_wait_name(obs.wait_result),
               static_cast<unsigned long>(obs.wait_result),
               static_cast<unsigned long>(obs.last_error),
               obs.queried ? 1 : 0, obs.query_ok ? 1 : 0,
               static_cast<unsigned long>(obs.bytes),
               static_cast<unsigned long>(obs.flags), obs.wsa_error,
               slot0_record_ok(obs, expected_bytes) ? 1 : 0);
}

// Explains why a recorded observation failed the verdict (debug text only).
inline const char* slot0_fail_reason(const slot_observation& obs,
                                     DWORD expected_bytes) noexcept {
  if (obs.event == nullptr)
    return "no independent event";
  if (obs.address == nullptr)
    return "no proxy address recorded";
  if (obs.wait_result == WAIT_TIMEOUT)
    return "wait timeout (WAIT_TIMEOUT)";
  if (obs.wait_result == WAIT_FAILED)
    return "wait failed (WAIT_FAILED)";
  if (obs.wait_result != WAIT_OBJECT_0)
    return "unexpected wait result";
  if (!obs.queried)
    return "query not executed";
  if (!obs.query_ok)
    return obs.wsa_error == WSA_IO_INCOMPLETE ? "query incomplete (996)"
                                              : "query failed";
  if (obs.bytes != expected_bytes)
    return "byte length mismatch";
  return "ok";
}

// Self-check for the slot0 verdict (FJ03-R3): each pure-value sample is named
// and passed to the formal slot0_record_ok(obs, 4) exactly once. Every sample
// prints sample, wait_result, queried, query_ok, bytes, the applicable error,
// expected and the actual return value; unqueried fields are printed as
// NOT-RUN. Only recorded observation fields are read (never a live
// GetLastError()); no event or socket is created here.
inline bool slot0_verdict_self_check() {
  int pass = 0;
  int total = 0;
  auto check_sample = [&](const char* sample, const slot_observation& obs,
                          bool expect_ok) {
    ++total;
    const bool actual = slot0_record_ok(obs, 4);
    const bool match = (actual == expect_ok);
    char queried_text[16];
    char query_ok_text[16];
    char bytes_text[32];
    if (obs.queried) {
      std::snprintf(queried_text, sizeof queried_text, "%d", 1);
      std::snprintf(query_ok_text, sizeof query_ok_text, "%d",
                    obs.query_ok ? 1 : 0);
      std::snprintf(bytes_text, sizeof bytes_text, "%lu",
                    static_cast<unsigned long>(obs.bytes));
    } else {
      std::snprintf(queried_text, sizeof queried_text, "NOT-RUN");
      std::snprintf(query_ok_text, sizeof query_ok_text, "NOT-RUN");
      std::snprintf(bytes_text, sizeof bytes_text, "NOT-RUN");
    }
    char last_error_text[32];
    if (obs.wait_result == WAIT_FAILED)
      std::snprintf(last_error_text, sizeof last_error_text, "%lu",
                    static_cast<unsigned long>(obs.last_error));
    else
      std::snprintf(last_error_text, sizeof last_error_text, "NOT-RUN");
    char wsa_error_text[32];
    if (obs.queried && !obs.query_ok)
      std::snprintf(wsa_error_text, sizeof wsa_error_text, "%d",
                    static_cast<int>(obs.wsa_error));
    else
      std::snprintf(wsa_error_text, sizeof wsa_error_text, "NOT-RUN");
    std::fprintf(stderr,
                 "J09 [slot0-selfcheck] sample=%s wait_result=%s(%lu) "
                 "queried=%s query_ok=%s bytes=%s last_error=%s "
                 "wsa_error=%s expected=%s actual=%s result=%s\n",
                 sample, slot0_wait_name(obs.wait_result),
                 static_cast<unsigned long>(obs.wait_result), queried_text,
                 query_ok_text, bytes_text, last_error_text, wsa_error_text,
                 expect_ok ? "accept" : "reject", actual ? "accept" : "reject",
                 match ? "match" : "MISMATCH");
    if (match)
      ++pass;
  };

  // 1. Complete 4-byte result: accepted.
  slot_observation ok{};
  ok.wait_result = WAIT_OBJECT_0;
  ok.queried = true;
  ok.query_ok = TRUE;
  ok.bytes = 4;
  check_sample("ok-4bytes", ok, true);

  // 2. Wait timeout: rejected, query never ran.
  slot_observation timeout{};
  timeout.wait_result = WAIT_TIMEOUT;
  check_sample("timeout", timeout, false);

  // 3. Wait failed: rejected with recorded GetLastError value.
  slot_observation wait_fail{};
  wait_fail.wait_result = WAIT_FAILED;
  wait_fail.last_error = ERROR_INVALID_HANDLE;
  check_sample("wait-failed", wait_fail, false);

  // 4. Query failed with WSA_IO_INCOMPLETE (996): rejected.
  slot_observation incomplete{};
  incomplete.wait_result = WAIT_OBJECT_0;
  incomplete.queried = true;
  incomplete.query_ok = FALSE;
  incomplete.wsa_error = WSA_IO_INCOMPLETE; // 996
  check_sample("query-failed-996", incomplete, false);

  // 5. Wrong length (3 instead of 4): rejected.
  slot_observation wrong_len = ok;
  wrong_len.bytes = 3;
  check_sample("wrong-len-3", wrong_len, false);

  std::fprintf(stderr, "J09 [slot0-selfcheck] summary: %d/%d matched\n", pass,
               total);
  return pass == total;
}

// RAII owner for the independent manual-reset event. It is created with a
// null name (low bit 0) and never OR-ed with 1. The handle outlives the
// inner io_context scope.
struct scoped_event {
  HANDLE h = nullptr;
  scoped_event() {
    h = ::CreateEventW(nullptr, TRUE, FALSE, nullptr);
  }
  ~scoped_event() {
    if (h)
      ::CloseHandle(h);
  }
  scoped_event(const scoped_event&) = delete;
  scoped_event& operator=(const scoped_event&) = delete;
  bool valid() const noexcept {
    return h != nullptr && (reinterpret_cast<std::uintptr_t>(h) & 1u) == 0;
  }
};

// Wraps a real cancellation slot. Every copy holds the same observation record
// pointer plus the real slot by value. emplace<T> forwards once, records the
// cancellation proxy's OVERLAPPED address, and (only when an event is
// present) sets ov->hEvent BEFORE returning the reference so the kernel
// submission observes it.
struct observed_slot {
  asio::cancellation_slot real;
  slot_observation* obs = nullptr;

  bool is_connected() const noexcept { return real.is_connected(); }

  template <class T, class... Args>
  T& emplace(Args&&... args) {
    T& ref = real.template emplace<T>(std::forward<Args>(args)...);
    if (obs) {
      ++obs->emplaces;
      OVERLAPPED* ov = static_cast<OVERLAPPED*>(std::addressof(ref));
      obs->address = ov;
      if (obs->event != nullptr)
        ov->hEvent = obs->event;
    }
    return ref;
  }
};

struct observed_handler {
  state* st = nullptr;
  slot_observation* obs = nullptr;
  asio::cancellation_slot real_slot;

  using cancellation_slot_type = observed_slot;
  observed_slot get_cancellation_slot() const noexcept {
    return observed_slot{real_slot, obs};
  }
  void operator()(asio::error_code ec, std::size_t n) const {
    ++st->calls;
    st->ec = ec;
    st->count = n;
  }
};

// Waits for the independent event (bounded 2000 ms), then queries the kernel
// result once with WSAGetOverlappedResult(FALSE) on the old socket handle.
// Only WAIT_OBJECT_0 is accepted; WAIT_FAILED captures GetLastError(), and a
// timeout is recorded separately. Any query failure (including 996) captures
// WSAGetLastError() immediately. The caller must not touch the proxy after
// the query. The verdict is slot0_record_ok(obs, expected_bytes).
inline bool wait_slot0_success(SOCKET s, slot_observation& obs,
                               DWORD expected_bytes) {
  if (obs.event == nullptr || obs.address == nullptr)
    return false;
  obs.queried = false;
  obs.query_ok = FALSE;
  obs.bytes = 0;
  obs.flags = 0;
  obs.wsa_error = 0;
  obs.wait_result = ::WaitForSingleObject(obs.event, 2000);
  if (obs.wait_result == WAIT_FAILED) {
    obs.last_error = ::GetLastError();
    return false;
  }
  if (obs.wait_result != WAIT_OBJECT_0)
    return false; // timeout (WAIT_TIMEOUT) recorded in wait_result
  DWORD bytes = 0;
  DWORD flags = 0;
  obs.query_ok =
      ::WSAGetOverlappedResult(s, obs.address, &bytes, FALSE, &flags);
  obs.queried = true;
  if (!obs.query_ok) {
    obs.wsa_error = ::WSAGetLastError();
    return false;
  }
  obs.bytes = bytes;
  obs.flags = flags;
  return slot0_record_ok(obs, expected_bytes);
}
#endif

// J01: minimal loopback — async receive suspends, async send completes both.
int run_j01() {
  asio::io_context io;
  const udp::endpoint loopback(asio::ip::address_v4::loopback(), 0);
  socket_t sender(io, loopback);
  socket_t receiver(io, loopback);
  udp_mmsg_view send_view(sender);
  udp_mmsg_view recv_view(receiver);

  std::array<char, 8> storage{};
  std::array<recv_desc, 1> rx{};
  rx[0].buffers = asio::buffer(storage);
  state rx_state;
  recv_view.async_recvmmsg_from_some(rx, handler{&rx_state});
  if (rx_state.calls != 0)
    return 1;

  std::array<char, 4> payload{'p', 'i', 'n', 'g'};
  std::array<send_desc, 1> tx{};
  tx[0].buffers = asio::buffer(payload);
  tx[0].destination = receiver.local_endpoint();
  state tx_state;
  send_view.async_sendmmsg_to_some(tx, handler{&tx_state});
  if (tx_state.calls != 0)
    return 2;

  io.run();
  if (tx_state.calls != 1 || tx_state.ec || tx_state.count != 1)
    return 3;
  if (rx_state.calls != 1 || rx_state.ec || rx_state.count != 1)
    return 4;
  if (tx[0].bytes_transferred != 4 || rx[0].bytes_transferred != 4)
    return 5;
  if (rx[0].source != sender.local_endpoint())
    return 6;
  if (std::string_view(storage.data(), 4) != "ping")
    return 7;

  return 0;
}

// J02-FA: sync/async 32 non-empty slots with one queued packet returns 1
// without waiting for a second; 16 queued packets complete in one round; the
// tail of each group keeps its complete metadata snapshot (bytes, flags,
// source) and each filled prefix slot checks payload, length, flags and real
// source.
int run_j02() {
  auto fail = [](const char* group, int code, const char* what,
                 const std::string& expected, const std::string& actual) {
    std::fprintf(stderr,
                 "J02 [%s] FAIL code=%d field=%s expected=%s actual=%s\n",
                 group, code, what, expected.c_str(), actual.c_str());
    return code;
  };
  auto len_text = [](std::size_t n) { return std::to_string(n); };
  auto ep_text = [](const udp::endpoint& ep) {
    return ep.address().to_string() + ":" + std::to_string(ep.port());
  };
  auto hex2 = [](unsigned char c) {
    static const char* digits = "0123456789abcdef";
    std::string s(2, '0');
    s[0] = digits[(c >> 4) & 0xf];
    s[1] = digits[c & 0xf];
    return s;
  };
  auto bytes2_text = [&](const char* p) {
    const unsigned char b0 = static_cast<unsigned char>(p[0]);
    const unsigned char b1 = static_cast<unsigned char>(p[1]);
    return "0x" + hex2(b0) + ",0x" + hex2(b1) + " ascii=" +
           std::string(p, 2);
  };
  auto sentinel_ep = [](std::size_t i) {
    return udp::endpoint(asio::ip::address_v4::loopback(),
                         static_cast<unsigned short>(1000 + i));
  };

  asio::io_context io;
  const udp::endpoint loopback(asio::ip::address_v4::loopback(), 0);
  socket_t sender(io, loopback);
  socket_t receiver(io, loopback);
  udp_mmsg_view recv_view(receiver);
  const udp::endpoint sender_ep = sender.local_endpoint();

  // Sync: 32 slots, 1 packet.
  {
    const char* g = "sync-1-of-32";
    const std::array<char, 2> payload{'s', '1'};
    const std::size_t sent =
        sender.send_to(asio::buffer(payload), receiver.local_endpoint());
    if (sent != payload.size())
      return fail(g, 1, "native send length", "2", len_text(sent));
    std::array<std::array<char, 8>, 32> storage{};
    std::array<recv_desc, 32> msgs{};
    std::array<std::size_t, 32> saved_bytes{};
    std::array<int, 32> saved_flags{};
    std::array<udp::endpoint, 32> saved_source{};
    for (std::size_t i = 0; i < msgs.size(); ++i) {
      msgs[i].buffers = asio::buffer(storage[i]);
      msgs[i].bytes_transferred = 900 + i;
      msgs[i].flags = static_cast<int>(100 + i);
      msgs[i].source = sentinel_ep(i);
      if (msgs[i].source == sender_ep)
        return fail(g, 5, "sentinel source", "!= sender_ep",
                    ep_text(msgs[i].source));
      saved_bytes[i] = msgs[i].bytes_transferred;
      saved_flags[i] = msgs[i].flags;
      saved_source[i] = msgs[i].source;
    }
    asio::error_code ec;
    const auto n = recv_view.recvmmsg_from_some(msgs, ec);
    const std::string ec_s = mmsg_test::ec_text(ec);
    if (ec || n != 1)
      return fail(g, 2, "recvmmsg_from_some (ec,count)", "ok/1",
                  ec_s + "/" + len_text(n));
    std::size_t prefix_checked = 0;
    std::size_t tail_checked = 0;
    long first_bad = -1;
    int bad_code = 0;
    std::string bad_field = "-";
    std::string bad_expected = "-";
    std::string bad_actual = "-";
    for (std::size_t i = 0; i < n; ++i) {
      ++prefix_checked;
      if (storage[i][0] != 's' || storage[i][1] != '1') {
        if (first_bad < 0) {
          first_bad = static_cast<long>(i);
          bad_code = 3;
          bad_field = "prefix payload";
          bad_expected = "s1";
          bad_actual = bytes2_text(storage[i].data());
        }
      }
      if (msgs[i].bytes_transferred != 2) {
        if (first_bad < 0) {
          first_bad = static_cast<long>(i);
          bad_code = 3;
          bad_field = "prefix bytes";
          bad_expected = "2";
          bad_actual = len_text(msgs[i].bytes_transferred);
        }
      }
      if (msgs[i].flags != 0) {
        if (first_bad < 0) {
          first_bad = static_cast<long>(i);
          bad_code = 3;
          bad_field = "prefix flags";
          bad_expected = "0";
          bad_actual = len_text(static_cast<std::size_t>(msgs[i].flags));
        }
      }
      if (msgs[i].source != sender_ep) {
        if (first_bad < 0) {
          first_bad = static_cast<long>(i);
          bad_code = 3;
          bad_field = "prefix source";
          bad_expected = ep_text(sender_ep);
          bad_actual = ep_text(msgs[i].source);
        }
      }
    }
    for (std::size_t i = n; i < msgs.size(); ++i) {
      ++tail_checked;
      if (msgs[i].bytes_transferred != saved_bytes[i]) {
        if (first_bad < 0) {
          first_bad = static_cast<long>(i);
          bad_code = 4;
          bad_field = "tail bytes";
          bad_expected = len_text(saved_bytes[i]);
          bad_actual = len_text(msgs[i].bytes_transferred);
        }
      }
      if (msgs[i].flags != saved_flags[i]) {
        if (first_bad < 0) {
          first_bad = static_cast<long>(i);
          bad_code = 4;
          bad_field = "tail flags";
          bad_expected = len_text(static_cast<std::size_t>(saved_flags[i]));
          bad_actual = len_text(static_cast<std::size_t>(msgs[i].flags));
        }
      }
      if (msgs[i].source != saved_source[i]) {
        if (first_bad < 0) {
          first_bad = static_cast<long>(i);
          bad_code = 4;
          bad_field = "tail source";
          bad_expected = ep_text(saved_source[i]);
          bad_actual = ep_text(msgs[i].source);
        }
      }
    }
    std::fprintf(stderr,
                 "J02 [%s] ec=%s count=%zu expected_count=1 "
                 "prefix_checked=%zu expected_prefix=1 tail_checked=%zu "
                 "expected_tail=31 first_bad=%ld payload=%s bytes=%zu "
                 "flags=%d source=%s expected_source=%s\n",
                 g, ec_s.c_str(), n, prefix_checked, tail_checked, first_bad,
                 bytes2_text(storage[0].data()).c_str(),
                 msgs[0].bytes_transferred, static_cast<int>(msgs[0].flags),
                 ep_text(msgs[0].source).c_str(), ep_text(sender_ep).c_str());
    if (first_bad >= 0)
      return fail(g, bad_code, bad_field.c_str(), bad_expected, bad_actual);
  }

  // Async: 32 slots, 1 packet.
  {
    const char* g = "async-1-of-32";
    io.restart();
    const std::array<char, 2> payload{'a', '1'};
    const std::size_t sent =
        sender.send_to(asio::buffer(payload), receiver.local_endpoint());
    if (sent != payload.size())
      return fail(g, 10, "native send length", "2", len_text(sent));
    std::array<std::array<char, 8>, 32> storage{};
    std::array<recv_desc, 32> msgs{};
    std::array<std::size_t, 32> saved_bytes{};
    std::array<int, 32> saved_flags{};
    std::array<udp::endpoint, 32> saved_source{};
    for (std::size_t i = 0; i < msgs.size(); ++i) {
      msgs[i].buffers = asio::buffer(storage[i]);
      msgs[i].bytes_transferred = 910 + i;
      msgs[i].flags = static_cast<int>(110 + i);
      msgs[i].source = sentinel_ep(i);
      if (msgs[i].source == sender_ep)
        return fail(g, 15, "sentinel source", "!= sender_ep",
                    ep_text(msgs[i].source));
      saved_bytes[i] = msgs[i].bytes_transferred;
      saved_flags[i] = msgs[i].flags;
      saved_source[i] = msgs[i].source;
    }
    state st;
    recv_view.async_recvmmsg_from_some(msgs, handler{&st});
    const int calls_before = st.calls;
    if (st.calls != 0)
      return fail(g, 11, "callback before run", "0",
                  len_text(static_cast<std::size_t>(st.calls)));
    io.run();
    const int calls_after = st.calls;
    const std::string ec_s = mmsg_test::ec_text(st.ec);
    const std::size_t count = st.count;
    if (st.calls != 1 || st.ec || st.count != 1)
      return fail(g, 12, "completion (ec,count)", "ok/1",
                  ec_s + "/" + len_text(count) + " calls=" +
                      std::to_string(calls_before) + "->" +
                      std::to_string(calls_after));
    std::size_t prefix_checked = 0;
    std::size_t tail_checked = 0;
    long first_bad = -1;
    int bad_code = 0;
    std::string bad_field = "-";
    std::string bad_expected = "-";
    std::string bad_actual = "-";
    for (std::size_t i = 0; i < count; ++i) {
      ++prefix_checked;
      if (storage[i][0] != 'a' || storage[i][1] != '1') {
        if (first_bad < 0) {
          first_bad = static_cast<long>(i);
          bad_code = 13;
          bad_field = "prefix payload";
          bad_expected = "a1";
          bad_actual = bytes2_text(storage[i].data());
        }
      }
      if (msgs[i].bytes_transferred != 2) {
        if (first_bad < 0) {
          first_bad = static_cast<long>(i);
          bad_code = 13;
          bad_field = "prefix bytes";
          bad_expected = "2";
          bad_actual = len_text(msgs[i].bytes_transferred);
        }
      }
      if (msgs[i].flags != 0) {
        if (first_bad < 0) {
          first_bad = static_cast<long>(i);
          bad_code = 13;
          bad_field = "prefix flags";
          bad_expected = "0";
          bad_actual = len_text(static_cast<std::size_t>(msgs[i].flags));
        }
      }
      if (msgs[i].source != sender_ep) {
        if (first_bad < 0) {
          first_bad = static_cast<long>(i);
          bad_code = 13;
          bad_field = "prefix source";
          bad_expected = ep_text(sender_ep);
          bad_actual = ep_text(msgs[i].source);
        }
      }
    }
    for (std::size_t i = count; i < msgs.size(); ++i) {
      ++tail_checked;
      if (msgs[i].bytes_transferred != saved_bytes[i]) {
        if (first_bad < 0) {
          first_bad = static_cast<long>(i);
          bad_code = 14;
          bad_field = "tail bytes";
          bad_expected = len_text(saved_bytes[i]);
          bad_actual = len_text(msgs[i].bytes_transferred);
        }
      }
      if (msgs[i].flags != saved_flags[i]) {
        if (first_bad < 0) {
          first_bad = static_cast<long>(i);
          bad_code = 14;
          bad_field = "tail flags";
          bad_expected = len_text(static_cast<std::size_t>(saved_flags[i]));
          bad_actual = len_text(static_cast<std::size_t>(msgs[i].flags));
        }
      }
      if (msgs[i].source != saved_source[i]) {
        if (first_bad < 0) {
          first_bad = static_cast<long>(i);
          bad_code = 14;
          bad_field = "tail source";
          bad_expected = ep_text(saved_source[i]);
          bad_actual = ep_text(msgs[i].source);
        }
      }
    }
    std::fprintf(stderr,
                 "J02 [%s] ec=%s count=%zu expected_count=1 calls=%d->%d "
                 "prefix_checked=%zu expected_prefix=1 tail_checked=%zu "
                 "expected_tail=31 first_bad=%ld payload=%s bytes=%zu "
                 "flags=%d source=%s expected_source=%s\n",
                 g, ec_s.c_str(), count, calls_before, calls_after,
                 prefix_checked, tail_checked, first_bad,
                 bytes2_text(storage[0].data()).c_str(),
                 msgs[0].bytes_transferred, static_cast<int>(msgs[0].flags),
                 ep_text(msgs[0].source).c_str(), ep_text(sender_ep).c_str());
    if (first_bad >= 0)
      return fail(g, bad_code, bad_field.c_str(), bad_expected, bad_actual);
  }

  // 16 queued packets complete in one round; tail slot 16 unchanged.
  {
    const char* g = "async-16-of-17";
    io.restart();
    for (int i = 0; i < 16; ++i) {
      const std::array<char, 2> p{static_cast<char>('a' + i),
                                  static_cast<char>('A' + i)};
      const std::size_t sent =
          sender.send_to(asio::buffer(p), receiver.local_endpoint());
      if (sent != p.size())
        return fail(g, 20, "native send length", "2", len_text(sent));
    }
    std::array<std::array<char, 8>, 17> storage{};
    std::array<recv_desc, 17> msgs{};
    std::array<std::size_t, 17> saved_bytes{};
    std::array<int, 17> saved_flags{};
    std::array<udp::endpoint, 17> saved_source{};
    for (std::size_t i = 0; i < msgs.size(); ++i) {
      msgs[i].buffers = asio::buffer(storage[i]);
      msgs[i].bytes_transferred = 555 + i;
      msgs[i].flags = static_cast<int>(120 + i);
      msgs[i].source = sentinel_ep(i);
      if (msgs[i].source == sender_ep)
        return fail(g, 25, "sentinel source", "!= sender_ep",
                    ep_text(msgs[i].source));
      saved_bytes[i] = msgs[i].bytes_transferred;
      saved_flags[i] = msgs[i].flags;
      saved_source[i] = msgs[i].source;
    }
    state st;
    recv_view.async_recvmmsg_from_some(msgs, handler{&st});
    const int calls_before = st.calls;
    if (st.calls != 0)
      return fail(g, 21, "callback before run", "0",
                  len_text(static_cast<std::size_t>(st.calls)));
    io.run();
    const int calls_after = st.calls;
    const std::string ec_s = mmsg_test::ec_text(st.ec);
    const std::size_t count = st.count;
    if (st.calls != 1 || st.ec || st.count != 16)
      return fail(g, 22, "completion (ec,count)", "ok/16",
                  ec_s + "/" + len_text(count) + " calls=" +
                      std::to_string(calls_before) + "->" +
                      std::to_string(calls_after));
    std::size_t prefix_checked = 0;
    std::size_t tail_checked = 0;
    long first_bad = -1;
    int bad_code = 0;
    std::string bad_field = "-";
    std::string bad_expected = "-";
    std::string bad_actual = "-";
    for (std::size_t i = 0; i < count; ++i) {
      const char want0 = static_cast<char>('a' + i);
      const char want1 = static_cast<char>('A' + i);
      ++prefix_checked;
      if (storage[i][0] != want0 || storage[i][1] != want1) {
        if (first_bad < 0) {
          first_bad = static_cast<long>(i);
          bad_code = 23;
          bad_field = "prefix payload";
          bad_expected = std::string(1, want0) + want1;
          bad_actual = bytes2_text(storage[i].data());
        }
      }
      if (msgs[i].bytes_transferred != 2) {
        if (first_bad < 0) {
          first_bad = static_cast<long>(i);
          bad_code = 23;
          bad_field = "prefix bytes";
          bad_expected = "2";
          bad_actual = len_text(msgs[i].bytes_transferred);
        }
      }
      if (msgs[i].flags != 0) {
        if (first_bad < 0) {
          first_bad = static_cast<long>(i);
          bad_code = 23;
          bad_field = "prefix flags";
          bad_expected = "0";
          bad_actual = len_text(static_cast<std::size_t>(msgs[i].flags));
        }
      }
      if (msgs[i].source != sender_ep) {
        if (first_bad < 0) {
          first_bad = static_cast<long>(i);
          bad_code = 23;
          bad_field = "prefix source";
          bad_expected = ep_text(sender_ep);
          bad_actual = ep_text(msgs[i].source);
        }
      }
    }
    for (std::size_t i = count; i < msgs.size(); ++i) {
      ++tail_checked;
      if (msgs[i].bytes_transferred != saved_bytes[i]) {
        if (first_bad < 0) {
          first_bad = static_cast<long>(i);
          bad_code = 24;
          bad_field = "tail bytes";
          bad_expected = len_text(saved_bytes[i]);
          bad_actual = len_text(msgs[i].bytes_transferred);
        }
      }
      if (msgs[i].flags != saved_flags[i]) {
        if (first_bad < 0) {
          first_bad = static_cast<long>(i);
          bad_code = 24;
          bad_field = "tail flags";
          bad_expected = len_text(static_cast<std::size_t>(saved_flags[i]));
          bad_actual = len_text(static_cast<std::size_t>(msgs[i].flags));
        }
      }
      if (msgs[i].source != saved_source[i]) {
        if (first_bad < 0) {
          first_bad = static_cast<long>(i);
          bad_code = 24;
          bad_field = "tail source";
          bad_expected = ep_text(saved_source[i]);
          bad_actual = ep_text(msgs[i].source);
        }
      }
    }
    const std::string first_payload =
        bytes2_text(storage[0].data());
    const std::string last_payload =
        bytes2_text(storage[count - 1].data());
    std::fprintf(stderr,
                 "J02 [%s] ec=%s count=%zu expected_count=16 calls=%d->%d "
                 "prefix_checked=%zu expected_prefix=16 tail_checked=%zu "
                 "expected_tail=1 first_bad=%ld first_payload=%s "
                 "last_payload=%s last_bytes=%zu last_flags=%d "
                 "last_source=%s expected_source=%s\n",
                 g, ec_s.c_str(), count, calls_before, calls_after,
                 prefix_checked, tail_checked, first_bad,
                 first_payload.c_str(), last_payload.c_str(),
                 msgs[count - 1].bytes_transferred,
                 static_cast<int>(msgs[count - 1].flags),
                 ep_text(msgs[count - 1].source).c_str(),
                 ep_text(sender_ep).c_str());
    if (first_bad >= 0)
      return fail(g, bad_code, bad_field.c_str(), bad_expected, bad_actual);
  }

  return 0;
}

// J03-FA: 9-byte datagram into a 4-byte slot — pre-queued and suspended paths
// must each report the real prefix, source, length and exact message_truncated
// flag; a later normal packet on the SAME slot/buffer/array clears the old
// truncation flags and reports the new source.
int run_j03() {
  asio::io_context io;
  const udp::endpoint loopback(asio::ip::address_v4::loopback(), 0);
  socket_t sender(io, loopback);
  socket_t receiver(io, loopback);
  udp_mmsg_view recv_view(receiver);

  const std::array<char, 9> big{'0', '1', '2', '3', '4', '5', '6', '7', '8'};
  const udp::endpoint sender_ep = sender.local_endpoint();

  auto fail = [](const char* group, int code, const char* what,
                 const std::string& expected, const std::string& actual) {
    std::fprintf(stderr,
                 "J03 [%s] FAIL code=%d field=%s expected=%s actual=%s\n",
                 group, code, what, expected.c_str(), actual.c_str());
    return code;
  };
  auto len_text = [](std::size_t n) { return std::to_string(n); };
  auto ep_text = [](const udp::endpoint& ep) {
    return ep.address().to_string() + ":" + std::to_string(ep.port());
  };
  auto hex2 = [](unsigned char c) {
    static const char* digits = "0123456789abcdef";
    std::string s(2, '0');
    s[0] = digits[(c >> 4) & 0xf];
    s[1] = digits[c & 0xf];
    return s;
  };
  auto bytes_text = [&](const char* p, std::size_t n) {
    std::string s;
    for (std::size_t i = 0; i < n; ++i) {
      if (i)
        s += ",";
      s += "0x" + hex2(static_cast<unsigned char>(p[i]));
    }
    s += " ascii=";
    s.append(p, n);
    return s;
  };

  // Pre-queued truncation: confirm all 9 bytes are readable before starting.
  {
    const char* g = "queued-trunc";
    const std::size_t sent =
        sender.send_to(asio::buffer(big), receiver.local_endpoint());
    if (sent != big.size())
      return fail(g, 1, "native send length", "9", len_text(sent));
    const std::size_t avail = receiver.available();
    if (avail != big.size())
      return fail(g, 1, "receiver available", "9", len_text(avail));
    std::array<char, 4> storage{};
    std::array<recv_desc, 1> msgs{};
    msgs[0].buffers = asio::buffer(storage);
    msgs[0].bytes_transferred = 777;
    msgs[0].flags = 5;
    msgs[0].source = udp::endpoint(asio::ip::address_v4::loopback(), 2);
    state st;
    recv_view.async_recvmmsg_from_some(msgs, handler{&st});
    const int calls_before = st.calls;
    if (st.calls != 0)
      return fail(g, 2, "callback before run", "0",
                  len_text(static_cast<std::size_t>(st.calls)));
    io.run();
    const int calls_after = st.calls;
    const std::string ec_s = mmsg_test::ec_text(st.ec);
    const std::size_t count = st.count;
    const std::size_t bytes = msgs[0].bytes_transferred;
    const unsigned fl = static_cast<unsigned>(msgs[0].flags);
    const std::string src = ep_text(msgs[0].source);
    const std::string prefix = bytes_text(storage.data(), 4);
    std::fprintf(stderr,
                 "J03 [%s] sent=%zu available=%zu calls=%d->%d ec=%s "
                 "count=%zu expected_count=1 bytes=%zu expected_bytes=4 "
                 "flags=%u expected_flags=%u (%s) prefix=%s "
                 "expected_prefix=0123 source=%s expected_source=%s\n",
                 g, sent, avail, calls_before, calls_after, ec_s.c_str(),
                 count, bytes,
                 fl, static_cast<unsigned>(asio::mmsg::message_truncated),
                 "message_truncated", prefix.c_str(), src.c_str(),
                 ep_text(sender_ep).c_str());
    if (st.calls != 1 || st.ec || st.count != 1)
      return fail(g, 3, "completion (ec,count)", "ok/1",
                  ec_s + "/" + len_text(count) + " calls=" +
                      std::to_string(calls_before) + "->" +
                      std::to_string(calls_after));
    if (bytes != 4)
      return fail(g, 4, "bytes_transferred", "4", len_text(bytes));
    if (msgs[0].flags != asio::mmsg::message_truncated)
      return fail(g, 5, "flags",
                  len_text(asio::mmsg::message_truncated), len_text(fl));
    if (msgs[0].source != sender_ep)
      return fail(g, 6, "source", ep_text(sender_ep), src);
    if (std::string_view(storage.data(), 4) != "0123")
      return fail(g, 7, "prefix", "0123", prefix);
  }

  // Suspended truncation: independent buffer and wrong-source sentinel; start
  // the receive on an empty queue (0 callbacks), then post the native send.
  std::array<char, 4> storage{};
  std::array<recv_desc, 1> msgs{};
  {
    io.restart();
    msgs[0].buffers = asio::buffer(storage);
    msgs[0].bytes_transferred = 888;
    msgs[0].flags = 6;
    msgs[0].source = udp::endpoint(asio::ip::address_v4::loopback(), 3);
    state st;
    std::size_t posted_sent = 0;
    recv_view.async_recvmmsg_from_some(msgs, handler{&st});
    const int calls_before = st.calls;
    if (st.calls != 0)
      return fail("pending-trunc", 10, "callback after initiate", "0",
                  len_text(static_cast<std::size_t>(st.calls)));
    asio::post(io, [&] {
      posted_sent = sender.send_to(asio::buffer(big),
                                   receiver.local_endpoint());
    });
    io.run();
    const int calls_after = st.calls;
    const std::string ec_s = mmsg_test::ec_text(st.ec);
    const std::size_t count = st.count;
    const std::size_t bytes = msgs[0].bytes_transferred;
    const unsigned fl = static_cast<unsigned>(msgs[0].flags);
    const std::string src = ep_text(msgs[0].source);
    const std::string prefix = bytes_text(storage.data(), 4);
    std::fprintf(stderr,
                 "J03 [pending-trunc] posted_sent=%zu calls=%d->%d ec=%s "
                 "count=%zu expected_count=1 bytes=%zu expected_bytes=4 "
                 "flags=%u expected_flags=%u (%s) prefix=%s "
                 "expected_prefix=0123 source=%s expected_source=%s\n",
                 posted_sent, calls_before, calls_after, ec_s.c_str(), count,
                 bytes,
                 fl, static_cast<unsigned>(asio::mmsg::message_truncated),
                 "message_truncated", prefix.c_str(), src.c_str(),
                 ep_text(sender_ep).c_str());
    if (posted_sent != big.size())
      return fail("pending-trunc", 11, "native send length", "9",
                  len_text(posted_sent));
    if (st.calls != 1 || st.ec || st.count != 1)
      return fail("pending-trunc", 12, "completion (ec,count)", "ok/1",
                  ec_s + "/" + len_text(count) + " calls=" +
                      std::to_string(calls_before) + "->" +
                      std::to_string(calls_after));
    if (bytes != 4)
      return fail("pending-trunc", 13, "bytes_transferred", "4",
                  len_text(bytes));
    if (msgs[0].flags != asio::mmsg::message_truncated)
      return fail("pending-trunc", 14, "flags",
                  len_text(asio::mmsg::message_truncated), len_text(fl));
    if (msgs[0].source != sender_ep)
      return fail("pending-trunc", 15, "source", ep_text(sender_ep), src);
    if (std::string_view(storage.data(), 4) != "0123")
      return fail("pending-trunc", 16, "prefix", "0123", prefix);
    // The old truncation flag is still visible on the suspended-group slot
    // before reuse.
    if (msgs[0].flags != asio::mmsg::message_truncated)
      return fail("pending-trunc", 17, "old truncation flag visible",
                  "message_truncated", len_text(fl));
  }

  // Reuse the SAME suspended-group array, slot and buffer with a different
  // dynamic-port sender and "ok!": no rebuild, no metadata reset; flags must
  // clear and the source must be the new sender.
  {
    io.restart();
    const unsigned old_flags = static_cast<unsigned>(msgs[0].flags);
    const std::string old_source = ep_text(msgs[0].source);
    socket_t sender2(io, loopback);
    const udp::endpoint sender2_ep = sender2.local_endpoint();
    if (sender2_ep == sender_ep)
      return fail("reuse", 20, "distinct sender ports", "different",
                  ep_text(sender2_ep));
    const std::array<char, 3> small{'o', 'k', '!'};
    const std::size_t sent =
        sender2.send_to(asio::buffer(small), receiver.local_endpoint());
    if (sent != small.size())
      return fail("reuse", 21, "native send length", "3", len_text(sent));
    // storage still holds the truncated prefix "0123"; the new packet is
    // shorter (3 bytes) so the last byte must remain '3'.
    state st;
    recv_view.async_recvmmsg_from_some(msgs, handler{&st});
    const int calls_before = st.calls;
    if (st.calls != 0)
      return fail("reuse", 22, "callback before run", "0",
                  len_text(static_cast<std::size_t>(st.calls)));
    io.run();
    const int calls_after = st.calls;
    const std::string ec_s = mmsg_test::ec_text(st.ec);
    const std::size_t count = st.count;
    const std::size_t bytes = msgs[0].bytes_transferred;
    const unsigned fl = static_cast<unsigned>(msgs[0].flags);
    const std::string src = ep_text(msgs[0].source);
    const std::string prefix = bytes_text(storage.data(), 3);
    const char tail = storage[3];
    std::fprintf(stderr,
                 "J03 [reuse] sent=%zu old_flags=%u old_source=%s "
                 "calls=%d->%d ec=%s count=%zu expected_count=1 bytes=%zu "
                 "expected_bytes=3 flags=%u expected_flags=0 prefix=%s "
                 "expected_prefix=ok! tail=0x%02x (%c) expected_tail=3 "
                 "source=%s expected_source=%s source_changed=%d\n",
                 sent, old_flags, old_source.c_str(), calls_before,
                 calls_after, ec_s.c_str(), count, bytes, fl, prefix.c_str(),
                 static_cast<unsigned>(static_cast<unsigned char>(tail)), tail,
                 src.c_str(),
                 ep_text(sender2_ep).c_str(),
                 src != old_source ? 1 : 0);
    if (st.calls != 1 || st.ec || st.count != 1)
      return fail("reuse", 23, "completion (ec,count)", "ok/1",
                  ec_s + "/" + len_text(count) + " calls=" +
                      std::to_string(calls_before) + "->" +
                      std::to_string(calls_after));
    if (bytes != 3)
      return fail("reuse", 24, "bytes_transferred", "3", len_text(bytes));
    if (msgs[0].flags != 0)
      return fail("reuse", 25, "flags (cleared)", "0", len_text(fl));
    if (msgs[0].source != sender2_ep)
      return fail("reuse", 26, "source", ep_text(sender2_ep), src);
    if (std::string_view(storage.data(), 3) != "ok!" || storage[3] != '3')
      return fail("reuse", 27, "payload/old tail byte", "ok!/3",
                  prefix + " tail=" + std::string(1, tail));
  }

  return 0;
}

// J04-FA: non-zero flags (including message_peek) rejected for sync/async send
// and receive; the descriptor snapshot is compared immediately after the
// error and before any reuse; each send group natively checks the peer queue
// is empty; each receive group natively reads the pre-queued "pek" once after
// the error and then sees would_block.
int run_j04() {
  auto fail = [](const char* group, int code, const char* what,
                 const std::string& expected, const std::string& actual) {
    std::fprintf(stderr,
                 "J04 [%s] FAIL code=%d field=%s expected=%s actual=%s\n",
                 group, code, what, expected.c_str(), actual.c_str());
    return code;
  };
  auto len_text = [](std::size_t n) { return std::to_string(n); };
  auto ep_text = [](const udp::endpoint& ep) {
    return ep.address().to_string() + ":" + std::to_string(ep.port());
  };
  auto hex2 = [](unsigned char c) {
    static const char* digits = "0123456789abcdef";
    std::string s(2, '0');
    s[0] = digits[(c >> 4) & 0xf];
    s[1] = digits[c & 0xf];
    return s;
  };
  auto bytes_text = [&](const char* p, std::size_t n) {
    std::string s;
    for (std::size_t i = 0; i < n; ++i) {
      if (i)
        s += ",";
      s += "0x" + hex2(static_cast<unsigned char>(p[i]));
    }
    s += " ascii=";
    s.append(p, n);
    return s;
  };

  asio::io_context io;
  const udp::endpoint loopback(asio::ip::address_v4::loopback(), 0);
  socket_t sender(io, loopback);
  socket_t receiver(io, loopback);
  udp_mmsg_view send_view(sender);
  udp_mmsg_view recv_view(receiver);
  const udp::endpoint sender_ep = sender.local_endpoint();
  const udp::endpoint receiver_ep = receiver.local_endpoint();

  const std::array<char, 3> payload{'p', 'e', 'k'};

  // Sync send with non-zero flags: non-zero sentinel bytes and saved
  // destination; check unchanged, then peer queue is empty.
  {
    const char* g = "sync-send-peek";
    std::array<send_desc, 1> tx{};
    tx[0].buffers = asio::buffer(payload);
    tx[0].destination = receiver_ep;
    tx[0].bytes_transferred = 1234;
    const auto saved_dest = tx[0].destination;
    asio::error_code ec;
    const auto n =
        send_view.sendmmsg_to_some(tx, asio::socket_base::message_peek, ec);
    const std::string ec_s = mmsg_test::ec_text(ec);
    const std::size_t count = n;
    const std::size_t after_bytes = tx[0].bytes_transferred;
    const udp::endpoint after_dest = tx[0].destination;
    receiver.non_blocking(true);
    std::array<char, 8> storage{};
    udp::endpoint from;
    asio::error_code pec;
    receiver.receive_from(asio::buffer(storage), from, 0, pec);
    const std::string peer_ec = mmsg_test::ec_text(pec);
    receiver.non_blocking(false);
    std::fprintf(stderr,
                 "J04 [%s] ec=%s count=%zu expected=(invalid_argument,0) "
                 "snapshot_bytes=%zu expected_bytes=1234 dest=%s "
                 "expected_dest=%s snapshot_same=%d peer_read=%s "
                 "expected_peer=would_block\n",
                 g, ec_s.c_str(), count, after_bytes,
                 ep_text(after_dest).c_str(), ep_text(saved_dest).c_str(),
                 (after_bytes == 1234 && after_dest == saved_dest) ? 1 : 0,
                 peer_ec.c_str());
    if (n != 0 || ec != asio::error::invalid_argument)
      return fail(g, 1, "sendmmsg_to_some (count,ec)", "0/invalid_argument",
                  ec_s + "/" + len_text(count));
    if (tx[0].bytes_transferred != 1234 || tx[0].destination != saved_dest)
      return fail(g, 2, "descriptor snapshot",
                  "bytes=1234 dest=" + ep_text(saved_dest),
                  "bytes=" + len_text(after_bytes) + " dest=" +
                      ep_text(after_dest));
    if (pec != asio::error::would_block)
      return fail(g, 3, "peer queue after error", "would_block", peer_ec);
  }

  // Async send with non-zero flags.
  {
    const char* g = "async-send-peek";
    io.restart();
    std::array<send_desc, 1> tx{};
    tx[0].buffers = asio::buffer(payload);
    tx[0].destination = receiver_ep;
    tx[0].bytes_transferred = 4321;
    const auto saved_dest = tx[0].destination;
    state st;
    send_view.async_sendmmsg_to_some(tx, asio::socket_base::message_peek,
                                     handler{&st});
    const int calls_before = st.calls;
    if (st.calls != 0)
      return fail(g, 4, "callback before run", "0",
                  len_text(static_cast<std::size_t>(st.calls)));
    io.run();
    const int calls_after = st.calls;
    const std::string ec_s = mmsg_test::ec_text(st.ec);
    const std::size_t count = st.count;
    const std::size_t after_bytes = tx[0].bytes_transferred;
    const udp::endpoint after_dest = tx[0].destination;
    receiver.non_blocking(true);
    std::array<char, 8> storage{};
    udp::endpoint from;
    asio::error_code pec;
    receiver.receive_from(asio::buffer(storage), from, 0, pec);
    const std::string peer_ec = mmsg_test::ec_text(pec);
    receiver.non_blocking(false);
    std::fprintf(stderr,
                 "J04 [%s] calls=%d->%d ec=%s count=%zu "
                 "expected=(invalid_argument,0) snapshot_bytes=%zu "
                 "expected_bytes=4321 dest=%s expected_dest=%s "
                 "snapshot_same=%d peer_read=%s expected_peer=would_block\n",
                 g, calls_before, calls_after, ec_s.c_str(), count,
                 after_bytes, ep_text(after_dest).c_str(),
                 ep_text(saved_dest).c_str(),
                 (after_bytes == 4321 && after_dest == saved_dest) ? 1 : 0,
                 peer_ec.c_str());
    if (st.calls != 1 || st.ec != asio::error::invalid_argument ||
        st.count != 0)
      return fail(g, 5, "completion (ec,count)", "invalid_argument/0",
                  ec_s + "/" + len_text(count) + " calls=" +
                      std::to_string(calls_before) + "->" +
                      std::to_string(calls_after));
    if (tx[0].bytes_transferred != 4321 || tx[0].destination != saved_dest)
      return fail(g, 6, "descriptor snapshot",
                  "bytes=4321 dest=" + ep_text(saved_dest),
                  "bytes=" + len_text(after_bytes) + " dest=" +
                      ep_text(after_dest));
    if (pec != asio::error::would_block)
      return fail(g, 7, "peer queue after error", "would_block", peer_ec);
  }

  // Sync receive with non-zero flags: pre-queue "pek", confirm readable,
  // snapshot bytes/flags/source, error leaves them unchanged, then the native
  // peer reads "pek" once and would_block next.
  {
    const char* g = "sync-recv-peek";
    const std::size_t sent =
        sender.send_to(asio::buffer(payload), receiver_ep);
    if (sent != payload.size())
      return fail(g, 10, "native send length", "3", len_text(sent));
    const std::size_t avail = receiver.available();
    if (avail != payload.size())
      return fail(g, 11, "receiver available", "3", len_text(avail));
    std::array<char, 8> storage{};
    std::array<recv_desc, 1> rx{};
    rx[0].buffers = asio::buffer(storage);
    rx[0].bytes_transferred = 44;
    rx[0].flags = 8;
    const udp::endpoint wrong(asio::ip::address_v4::loopback(), 5);
    rx[0].source = wrong;
    asio::error_code ec;
    const auto n =
        recv_view.recvmmsg_from_some(rx, asio::socket_base::message_peek, ec);
    const std::string ec_s = mmsg_test::ec_text(ec);
    const std::size_t count = n;
    const std::size_t after_bytes = rx[0].bytes_transferred;
    const unsigned after_flags = static_cast<unsigned>(rx[0].flags);
    const udp::endpoint after_source = rx[0].source;
    receiver.non_blocking(true);
    std::array<char, 8> probe{};
    udp::endpoint from;
    asio::error_code pec;
    const auto pn =
        receiver.receive_from(asio::buffer(probe), from, 0, pec);
    const std::string first_ec = mmsg_test::ec_text(pec);
    const std::size_t first_n = pn;
    const udp::endpoint first_from = from;
    const std::string first_text(
        probe.data(), first_n < probe.size() ? first_n : probe.size());
    std::array<char, 8> probe2{};
    udp::endpoint from2;
    asio::error_code pec2;
    receiver.receive_from(asio::buffer(probe2), from2, 0, pec2);
    const std::string second_ec = mmsg_test::ec_text(pec2);
    receiver.non_blocking(false);
    std::fprintf(stderr,
                 "J04 [%s] sent=%zu available=%zu ec=%s count=%zu "
                 "expected=(invalid_argument,0) snapshot=(bytes=%zu flags=%u "
                 "source=%s) expected_snapshot=(bytes=44 flags=8 source=%s) "
                 "snapshot_same=%d native1=(%s,%zu,%s,%s) "
                 "expected_native1=(ok,3,pek,%s) native2=%s "
                 "expected_native2=would_block\n",
                 g, sent, avail, ec_s.c_str(), count, after_bytes,
                 after_flags, ep_text(after_source).c_str(),
                 ep_text(wrong).c_str(),
                 (after_bytes == 44 && after_flags == 8 &&
                  after_source == wrong) ? 1 : 0,
                 first_ec.c_str(), first_n,
                 bytes_text(first_text.data(), first_text.size()).c_str(),
                 ep_text(first_from).c_str(), ep_text(sender_ep).c_str(),
                 second_ec.c_str());
    if (n != 0 || ec != asio::error::invalid_argument)
      return fail(g, 12, "recvmmsg_from_some (count,ec)", "0/invalid_argument",
                  ec_s + "/" + len_text(count));
    if (rx[0].bytes_transferred != 44 || rx[0].flags != 8 ||
        rx[0].source != wrong)
      return fail(g, 13, "descriptor snapshot",
                  "bytes=44 flags=8 source=" + ep_text(wrong),
                  "bytes=" + len_text(after_bytes) + " flags=" +
                      len_text(after_flags) + " source=" +
                      ep_text(after_source));
    if (pec || pn != 3 || std::string_view(probe.data(), 3) != "pek" ||
        from != sender_ep)
      return fail(g, 14, "native read after error",
                  "ok/3/pek/" + ep_text(sender_ep),
                  first_ec + "/" + len_text(first_n) + "/" +
                      bytes_text(first_text.data(), first_text.size()) + "/" +
                      ep_text(first_from));
    if (pec2 != asio::error::would_block)
      return fail(g, 15, "native second read", "would_block", second_ec);
  }

  // Async receive with non-zero flags: pre-queue "pek", snapshot before the
  // async call, error leaves them unchanged, then the native peer reads it.
  {
    const char* g = "async-recv-peek";
    io.restart();
    const std::size_t sent =
        sender.send_to(asio::buffer(payload), receiver_ep);
    if (sent != payload.size())
      return fail(g, 20, "native send length", "3", len_text(sent));
    const std::size_t avail = receiver.available();
    if (avail != payload.size())
      return fail(g, 21, "receiver available", "3", len_text(avail));
    std::array<char, 8> storage{};
    std::array<recv_desc, 1> rx{};
    rx[0].buffers = asio::buffer(storage);
    rx[0].bytes_transferred = 55;
    rx[0].flags = 9;
    const udp::endpoint wrong(asio::ip::address_v4::loopback(), 6);
    rx[0].source = wrong;
    state st;
    recv_view.async_recvmmsg_from_some(rx, asio::socket_base::message_peek,
                                       handler{&st});
    const int calls_before = st.calls;
    if (st.calls != 0)
      return fail(g, 22, "callback before run", "0",
                  len_text(static_cast<std::size_t>(st.calls)));
    io.run();
    const int calls_after = st.calls;
    const std::string ec_s = mmsg_test::ec_text(st.ec);
    const std::size_t count = st.count;
    const std::size_t after_bytes = rx[0].bytes_transferred;
    const unsigned after_flags = static_cast<unsigned>(rx[0].flags);
    const udp::endpoint after_source = rx[0].source;
    receiver.non_blocking(true);
    std::array<char, 8> probe{};
    udp::endpoint from;
    asio::error_code pec;
    const auto pn =
        receiver.receive_from(asio::buffer(probe), from, 0, pec);
    const std::string first_ec = mmsg_test::ec_text(pec);
    const std::size_t first_n = pn;
    const udp::endpoint first_from = from;
    const std::string first_text(
        probe.data(), first_n < probe.size() ? first_n : probe.size());
    std::array<char, 8> probe2{};
    udp::endpoint from2;
    asio::error_code pec2;
    receiver.receive_from(asio::buffer(probe2), from2, 0, pec2);
    const std::string second_ec = mmsg_test::ec_text(pec2);
    receiver.non_blocking(false);
    std::fprintf(stderr,
                 "J04 [%s] sent=%zu available=%zu calls=%d->%d ec=%s "
                 "count=%zu expected=(invalid_argument,0) "
                 "snapshot=(bytes=%zu flags=%u source=%s) "
                 "expected_snapshot=(bytes=55 flags=9 source=%s) "
                 "snapshot_same=%d native1=(%s,%zu,%s,%s) "
                 "expected_native1=(ok,3,pek,%s) native2=%s "
                 "expected_native2=would_block\n",
                 g, sent, avail, calls_before, calls_after, ec_s.c_str(),
                 count, after_bytes, after_flags, ep_text(after_source).c_str(),
                 ep_text(wrong).c_str(),
                 (after_bytes == 55 && after_flags == 9 &&
                  after_source == wrong) ? 1 : 0,
                 first_ec.c_str(), first_n,
                 bytes_text(first_text.data(), first_text.size()).c_str(),
                 ep_text(first_from).c_str(), ep_text(sender_ep).c_str(),
                 second_ec.c_str());
    if (st.calls != 1 || st.ec != asio::error::invalid_argument ||
        st.count != 0)
      return fail(g, 23, "completion (ec,count)", "invalid_argument/0",
                  ec_s + "/" + len_text(count) + " calls=" +
                      std::to_string(calls_before) + "->" +
                      std::to_string(calls_after));
    if (rx[0].bytes_transferred != 55 || rx[0].flags != 9 ||
        rx[0].source != wrong)
      return fail(g, 24, "descriptor snapshot",
                  "bytes=55 flags=9 source=" + ep_text(wrong),
                  "bytes=" + len_text(after_bytes) + " flags=" +
                      len_text(after_flags) + " source=" +
                      ep_text(after_source));
    if (pec || pn != 3 || std::string_view(probe.data(), 3) != "pek" ||
        from != sender_ep)
      return fail(g, 25, "native read after error",
                  "ok/3/pek/" + ep_text(sender_ep),
                  first_ec + "/" + len_text(first_n) + "/" +
                      bytes_text(first_text.data(), first_text.size()) + "/" +
                      ep_text(first_from));
    if (pec2 != asio::error::would_block)
      return fail(g, 26, "native second read", "would_block", second_ec);
  }

  // Empty batch succeeds.
  {
    std::span<recv_desc> empty;
    asio::error_code ec = asio::error::invalid_argument;
    const auto n = recv_view.recvmmsg_from_some(empty, ec);
    const std::string ec_s = mmsg_test::ec_text(ec);
    std::fprintf(stderr,
                 "J04 [empty-batch] ec=%s count=%zu expected=(ok,0)\n",
                 ec_s.c_str(), n);
    if (n != 0 || ec)
      return fail("empty-batch", 30, "recvmmsg_from_some (count,ec)", "0/ok",
                  len_text(n) + "/" + ec_s);
  }

  // Closed socket with a non-empty batch reports bad_descriptor.
  {
    socket_t closed(io, loopback);
    closed.close();
    udp_mmsg_view closed_view(closed);
    std::array<char, 8> storage{};
    std::array<recv_desc, 1> rx{};
    rx[0].buffers = asio::buffer(storage);
    asio::error_code ec;
    const auto n = closed_view.recvmmsg_from_some(rx, ec);
    const std::string ec_s = mmsg_test::ec_text(ec);
    std::fprintf(stderr,
                 "J04 [closed] ec=%s count=%zu expected=(bad_descriptor,0)\n",
                 ec_s.c_str(), n);
    if (n != 0 || ec != asio::error::bad_descriptor)
      return fail("closed", 31, "recvmmsg_from_some (count,ec)",
                  "0/bad_descriptor", len_text(n) + "/" + ec_s);
  }

  return 0;
}

// J05: cancellation — socket.cancel(), socket.close() and per-operation
// terminal/partial/total each complete with operation_aborted, 0.
int run_j05() {
  const udp::endpoint loopback(asio::ip::address_v4::loopback(), 0);

  auto make_recv = [&](asio::io_context& io) {
    socket_t receiver(io, loopback);
    return receiver;
  };
  (void)make_recv;

  struct cancellable_handler {
    state* st = nullptr;
    asio::cancellation_slot slot;
    using cancellation_slot_type = asio::cancellation_slot;
    cancellation_slot_type get_cancellation_slot() const noexcept {
      return slot;
    }
    void operator()(asio::error_code ec, std::size_t n) const {
      ++st->calls;
      st->ec = ec;
      st->count = n;
    }
  };

  // socket.cancel()
  {
    asio::io_context io;
    socket_t receiver(io, loopback);
    udp_mmsg_view view(receiver);
    std::array<char, 8> storage{};
    std::array<recv_desc, 1> rx{};
    rx[0].buffers = asio::buffer(storage);
    state st;
    view.async_recvmmsg_from_some(rx, handler{&st});
    receiver.cancel();
    io.run();
    if (st.calls != 1 || st.ec != asio::error::operation_aborted ||
        st.count != 0)
      return 1;
  }

  // socket.close()
  {
    asio::io_context io;
    socket_t receiver(io, loopback);
    udp_mmsg_view view(receiver);
    std::array<char, 8> storage{};
    std::array<recv_desc, 1> rx{};
    rx[0].buffers = asio::buffer(storage);
    state st;
    view.async_recvmmsg_from_some(rx, handler{&st});
    receiver.close();
    io.run();
    if (st.calls != 1 || st.ec != asio::error::operation_aborted ||
        st.count != 0)
      return 2;
  }

  // Per-operation cancellation: terminal, partial, total.
  const asio::cancellation_type types[] = {
      asio::cancellation_type::terminal,
      asio::cancellation_type::partial,
      asio::cancellation_type::total,
  };
  for (int i = 0; i < 3; ++i) {
    asio::io_context io;
    socket_t receiver(io, loopback);
    udp_mmsg_view view(receiver);
    asio::cancellation_signal sig;
    state st;
    cancellable_handler h{&st, sig.slot()};
    std::array<char, 8> storage{};
    std::array<recv_desc, 1> rx{};
    rx[0].buffers = asio::buffer(storage);
    view.async_recvmmsg_from_some(rx, h);
    sig.emit(types[i]);
    io.run();
    if (st.calls != 1 || st.ec != asio::error::operation_aborted ||
        st.count != 0)
      return 3 + i;
  }

  return 0;
}

// J06: abandoning an un-woken read — no callback, metadata untouched, captured
// resource released, allocations balanced. Shared fixture: storage, rx, state
// and the allocator log live OUTSIDE the inner io_context scope so they can
// be inspected after the context is destroyed.
int run_j06() {
  using mmsg_test::allocation_log;
  using mmsg_test::tracking_allocator;
  const udp::endpoint loopback(asio::ip::address_v4::loopback(), 0);

  state outer_state;
  allocation_log log;
  std::array<char, 8> storage{};
  std::array<recv_desc, 1> rx{};
  rx[0].buffers = asio::buffer(storage);
  rx[0].bytes_transferred = 77;
  rx[0].flags = 5;
  rx[0].source = udp::endpoint(asio::ip::address_v4::loopback(), 3);
  const auto sentinel_source = rx[0].source;

  {
    asio::io_context io;
    socket_t receiver(io, loopback);
    udp_mmsg_view view(receiver);
    auto cap = std::make_shared<captured>();

    struct cap_handler {
      state* st;
      std::shared_ptr<captured> c;
      void operator()(asio::error_code ec, std::size_t n) const {
        ++st->calls;
        st->ec = ec;
        st->count = n;
      }
    };
    // Bind the tracking allocator; drop our own reference to the captured
    // resource after initiation so only the handler owns it.
    auto bound = asio::bind_allocator(
        tracking_allocator<char>{&log}, cap_handler{&outer_state, cap});
    view.async_recvmmsg_from_some(rx, bound);
    cap.reset();
    if (outer_state.calls != 0)
      return 1;
    // Initiation succeeded and still holds the op: at least one allocation.
    if (log.events.empty())
      return 5;
    // Do not send, cancel, run or poll; destroy the context to abandon.
  }

  // Only after the whole inner scope (including io) is destroyed can we
  // conclude abandonment.
  if (outer_state.calls != 0)
    return 2;
  if (captured::alive != 0)
    return 3;
  // All metadata sentinels unchanged.
  if (rx[0].bytes_transferred != 77 || rx[0].flags != 5 ||
      rx[0].source != sentinel_source)
    return 6;
  // Allocations balanced (at least one, all freed).
  if (log.events.empty())
    return 7;
  if (log.alive != 0)
    return 8;
  for (const auto& e : log.events)
    if (!e.freed)
      return 9;

  // stop/restart/run is not destroy.
  {
    asio::io_context io;
    socket_t sender(io, loopback);
    socket_t receiver(io, loopback);
    udp_mmsg_view view(receiver);
    std::array<char, 8> storage2{};
    std::array<recv_desc, 1> rx2{};
    rx2[0].buffers = asio::buffer(storage2);
    state st;
    view.async_recvmmsg_from_some(rx2, handler{&st});
    io.stop();
    io.restart();
    const std::array<char, 2> payload{'o', 'k'};
    asio::post(io, [&] {
      sender.send_to(asio::buffer(payload), receiver.local_endpoint());
    });
    io.run();
    if (st.calls != 1 || st.ec || st.count != 1)
      return 4;
    if (rx2[0].bytes_transferred != 2 || storage2[0] != 'o' ||
        storage2[1] != 'k')
      return 10;
    if (rx2[0].source != sender.local_endpoint())
      return 11;
  }

  return 0;
}

// J07: a pre-queued read that is consumed during initiation (ready path) but
// never dispatched. Negative case: destroy the context without running; the
// first slot and the tail slot keep their non-zero sentinels and no callback
// runs. Positive case: the same setup, then run once — only the first slot is
// committed.
int run_j07() {
  using mmsg_test::allocation_log;
  using mmsg_test::tracking_allocator;
  const udp::endpoint loopback(asio::ip::address_v4::loopback(), 0);

  // Exclusive resource owned only by the handler; the destructor counter
  // increments exactly once when the last owner dies.
  struct j07_resource {
    int* dtor_count;
    explicit j07_resource(int* c) : dtor_count(c) {}
    j07_resource(j07_resource&& o) noexcept : dtor_count(o.dtor_count) {
      o.dtor_count = nullptr;
    }
    j07_resource& operator=(j07_resource&&) = delete;
    j07_resource(const j07_resource&) = delete;
    j07_resource& operator=(const j07_resource&) = delete;
    ~j07_resource() {
      if (dtor_count)
        ++*dtor_count;
    }
  };

  // ---- Negative: pre-queued, consumed during initiation, destroyed ----
  {
    allocation_log log;
    state st;
    std::array<std::array<char, 8>, 2> storage{};
    std::array<recv_desc, 2> rx{};
    rx[0].buffers = asio::buffer(storage[0]);
    rx[1].buffers = asio::buffer(storage[1]);
    rx[0].bytes_transferred = 88;
    rx[0].flags = 9;
    rx[0].source = udp::endpoint(asio::ip::address_v4::loopback(), 4);
    rx[1].bytes_transferred = 99;
    rx[1].flags = 10;
    rx[1].source = udp::endpoint(asio::ip::address_v4::loopback(), 5);
    const auto sentinel0 = rx[0].source;
    const auto sentinel1 = rx[1].source;
    std::size_t target_seq = 0;
    bool target_alive_after_start = false;
    bool alloc_freed_at_call = false;
    int dtor_count = 0;

    {
      asio::io_context io;
      socket_t sender(io, loopback);
      socket_t receiver(io, loopback);
      const std::array<char, 3> payload{'p', 'r', 'e'};
      sender.send_to(asio::buffer(payload), receiver.local_endpoint());

      // Precondition: the packet is readable before initiation.
      asio::error_code avail_ec;
      if (receiver.available(avail_ec) == 0 || avail_ec) {
        std::fprintf(stderr,
                     "J07 [ready-negative] precondition failed: queue not "
                     "readable before initiation\n");
        return 10;
      }

      struct j07_handler {
        state* st;
        allocation_log* log;
        std::size_t* seq;
        bool* freed_at_call;
        j07_resource res;
        j07_handler(state* s, allocation_log* l, std::size_t* q,
                    bool* f, int* d)
            : st(s), log(l), seq(q), freed_at_call(f), res(d) {}
        void operator()(asio::error_code ec, std::size_t n) {
          ++st->calls;
          st->ec = ec;
          st->count = n;
          if (log && seq && freed_at_call && *seq != 0)
            *freed_at_call = log->is_freed(*seq);
        }
      };

      udp_mmsg_view view(receiver);
      const std::size_t before = log.next_seq_number();
      view.async_recvmmsg_from_some(
          rx, asio::bind_allocator(
                  tracking_allocator<char>{&log},
                  j07_handler(&st, &log, &target_seq, &alloc_freed_at_call,
                              &dtor_count)));
      if (!log.unique_target_since(before, target_seq)) {
        std::fprintf(stderr,
                     "J07 [ready-negative] expected exactly one target op "
                     "allocation after seq %zu\n",
                     before);
        return 16;
      }
      target_alive_after_start = !log.is_freed(target_seq);

      // Single-threaded, no context drive: no callback yet, and the packet
      // has already been consumed during initiation (available dropped to 0).
      if (st.calls != 0) {
        std::fprintf(stderr,
                     "J07 [ready-negative] callback ran at initiation\n");
        return 11;
      }
      asio::error_code after_ec;
      if (receiver.available(after_ec) != 0 || after_ec) {
        std::fprintf(stderr,
                     "J07 [ready-negative] queue still readable after "
                     "initiation (available=%zu ec=%s); not proven consumed\n",
                     receiver.available(after_ec),
                     mmsg_test::ec_text(after_ec).c_str());
        return 12; // not proven consumed => precondition failure
      }
      if (!target_alive_after_start) {
        std::fprintf(stderr,
                     "J07 [ready-negative] target seq=%zu freed before "
                     "context destruction\n",
                     target_seq);
        return 17;
      }
#if defined(ASIO_MMSG_BACKEND_IOCP)
      if (asio::has_service<asio::detail::select_reactor>(io)) {
        std::fprintf(stderr,
                     "J07 [ready-negative] select_reactor present\n");
        return 18;
      }
#endif
      // Destroy the context with the op completed but not dispatched.
    }

    // Outside the inner scope: no callback, no metadata committed, target
    // released, resource destructed once, allocations balanced.
    const bool target_freed_after_scope = log.is_freed(target_seq);
    std::fprintf(stderr,
                 "J07 [ready-negative] target_seq=%zu alive_after_start=%d "
                 "freed_after_scope=%d calls=%d dtor_count=%d alive=%d "
                 "ec=%s n=%zu\n",
                 target_seq, target_alive_after_start ? 1 : 0,
                 target_freed_after_scope ? 1 : 0, st.calls, dtor_count,
                 log.alive, mmsg_test::ec_text(st.ec).c_str(), st.count);
    for (const auto& e : log.snapshot_events())
      std::fprintf(stderr,
                   "J07 [ready-negative]   seq=%zu bytes=%zu target=%d "
                   "freed=%d\n",
                   e.seq, e.bytes, e.target ? 1 : 0, e.freed ? 1 : 0);
    if (st.calls != 0) {
      std::fprintf(stderr, "J07 [ready-negative] expected 0 callbacks\n");
      return 13;
    }
    if (rx[0].bytes_transferred != 88 || rx[0].flags != 9 ||
        rx[0].source != sentinel0) {
      std::fprintf(stderr,
                   "J07 [ready-negative] head sentinel changed: "
                   "bytes=%zu flags=%d port=%u\n",
                   rx[0].bytes_transferred, static_cast<int>(rx[0].flags),
                   rx[0].source.port());
      return 14;
    }
    if (rx[1].bytes_transferred != 99 || rx[1].flags != 10 ||
        rx[1].source != sentinel1) {
      std::fprintf(stderr,
                   "J07 [ready-negative] tail sentinel changed: "
                   "bytes=%zu flags=%d port=%u\n",
                   rx[1].bytes_transferred, static_cast<int>(rx[1].flags),
                   rx[1].source.port());
      return 15;
    }
    if (!target_alive_after_start || !target_freed_after_scope) {
      std::fprintf(stderr,
                   "J07 [ready-negative] target op lifetime wrong: "
                   "alive_after_start=%d freed_after_scope=%d\n",
                   target_alive_after_start ? 1 : 0,
                   target_freed_after_scope ? 1 : 0);
      return 19;
    }
    if (dtor_count != 1) {
      std::fprintf(stderr,
                   "J07 [ready-negative] resource dtor_count=%d expected 1\n",
                   dtor_count);
      return 20;
    }
    if (log.events.empty() || !log.balanced()) {
      std::fprintf(stderr,
                   "J07 [ready-negative] allocations not balanced: "
                   "events=%zu alive=%d\n",
                   log.events.size(), log.alive);
      return 21;
    }
  }

  // ---- Positive: same setup, run once; only the first slot is committed ----
  {
    allocation_log log;
    state st;
    std::array<std::array<char, 8>, 2> storage{};
    std::array<recv_desc, 2> rx{};
    rx[0].buffers = asio::buffer(storage[0]);
    rx[1].buffers = asio::buffer(storage[1]);
    rx[1].bytes_transferred = 99;
    rx[1].flags = 10;
    rx[1].source = udp::endpoint(asio::ip::address_v4::loopback(), 5);
    const auto sentinel1 = rx[1].source;
    std::size_t target_seq = 0;
    bool target_alive_after_start = false;
    bool alloc_freed_at_call = false;
    int dtor_count = 0;

    asio::io_context io;
    socket_t sender(io, loopback);
    socket_t receiver(io, loopback);
    const std::array<char, 3> payload{'p', 'o', 's'};
    sender.send_to(asio::buffer(payload), receiver.local_endpoint());

    asio::error_code avail_ec;
    if (receiver.available(avail_ec) == 0 || avail_ec) {
      std::fprintf(stderr,
                   "J07 [ready-positive] precondition failed: queue not "
                   "readable before initiation\n");
      return 22;
    }

    struct j07_handler {
      state* st;
      allocation_log* log;
      std::size_t* seq;
      bool* freed_at_call;
      j07_resource res;
      j07_handler(state* s, allocation_log* l, std::size_t* q, bool* f, int* d)
          : st(s), log(l), seq(q), freed_at_call(f), res(d) {}
      void operator()(asio::error_code ec, std::size_t n) {
        ++st->calls;
        st->ec = ec;
        st->count = n;
        if (log && seq && freed_at_call && *seq != 0)
          *freed_at_call = log->is_freed(*seq);
      }
    };

    udp_mmsg_view view(receiver);
    const std::size_t before = log.next_seq_number();
    view.async_recvmmsg_from_some(
        rx, asio::bind_allocator(
                tracking_allocator<char>{&log},
                j07_handler(&st, &log, &target_seq, &alloc_freed_at_call,
                            &dtor_count)));
    if (!log.unique_target_since(before, target_seq)) {
      std::fprintf(stderr,
                   "J07 [ready-positive] expected exactly one target op "
                   "allocation after seq %zu\n",
                   before);
      return 27;
    }
    target_alive_after_start = !log.is_freed(target_seq);
    if (st.calls != 0) {
      std::fprintf(stderr,
                   "J07 [ready-positive] callback ran at initiation\n");
      return 23;
    }
    asio::error_code after_ec;
    if (receiver.available(after_ec) != 0 || after_ec) {
      std::fprintf(stderr,
                   "J07 [ready-positive] queue still readable after "
                   "initiation (available=%zu ec=%s)\n",
                   receiver.available(after_ec),
                   mmsg_test::ec_text(after_ec).c_str());
      return 28;
    }
    io.run();
#if defined(ASIO_MMSG_BACKEND_IOCP)
    if (asio::has_service<asio::detail::select_reactor>(io)) {
      std::fprintf(stderr, "J07 [ready-positive] select_reactor present\n");
      return 29;
    }
#endif
    const bool target_freed_after_run = log.is_freed(target_seq);
    std::fprintf(stderr,
                 "J07 [ready-positive] target_seq=%zu alive_after_start=%d "
                 "freed_at_call=%d freed_after_run=%d calls=%d dtor_count=%d "
                 "alive=%d ec=%s n=%zu\n",
                 target_seq, target_alive_after_start ? 1 : 0,
                 alloc_freed_at_call ? 1 : 0,
                 target_freed_after_run ? 1 : 0, st.calls, dtor_count,
                 log.alive, mmsg_test::ec_text(st.ec).c_str(), st.count);
    for (const auto& e : log.snapshot_events())
      std::fprintf(stderr,
                   "J07 [ready-positive]   seq=%zu bytes=%zu target=%d "
                   "freed=%d\n",
                   e.seq, e.bytes, e.target ? 1 : 0, e.freed ? 1 : 0);
    if (st.calls != 1 || st.ec || st.count != 1) {
      std::fprintf(stderr,
                   "J07 [ready-positive] expected once ({},1); got calls=%d "
                   "ec=%s n=%zu\n",
                   st.calls, mmsg_test::ec_text(st.ec).c_str(), st.count);
      return 24;
    }
    // First slot committed: length, flags cleared, source, payload.
    if (rx[0].bytes_transferred != 3 || rx[0].flags != 0) {
      std::fprintf(stderr,
                   "J07 [ready-positive] first slot bytes=%zu flags=%d\n",
                   rx[0].bytes_transferred, static_cast<int>(rx[0].flags));
      return 25;
    }
    if (rx[0].source != sender.local_endpoint()) {
      std::fprintf(stderr,
                   "J07 [ready-positive] first slot source port=%u expected "
                   "%u\n",
                   rx[0].source.port(),
                   sender.local_endpoint().port());
      return 26;
    }
    if (std::string_view(storage[0].data(), 3) != "pos") {
      std::fprintf(stderr, "J07 [ready-positive] payload mismatch\n");
      return 30;
    }
    // Tail slot untouched.
    if (rx[1].bytes_transferred != 99 || rx[1].flags != 10 ||
        rx[1].source != sentinel1) {
      std::fprintf(stderr,
                   "J07 [ready-positive] tail sentinel changed: "
                   "bytes=%zu flags=%d port=%u\n",
                   rx[1].bytes_transferred, static_cast<int>(rx[1].flags),
                   rx[1].source.port());
      return 31;
    }
    if (!target_alive_after_start || !alloc_freed_at_call ||
        !target_freed_after_run) {
      std::fprintf(stderr,
                   "J07 [ready-positive] target lifetime: alive_after_start=%d "
                   "freed_at_call=%d freed_after_run=%d\n",
                   target_alive_after_start ? 1 : 0,
                   alloc_freed_at_call ? 1 : 0,
                   target_freed_after_run ? 1 : 0);
      return 32;
    }
    if (dtor_count != 1) {
      std::fprintf(stderr,
                   "J07 [ready-positive] resource dtor_count=%d expected 1\n",
                   dtor_count);
      return 33;
    }
    if (log.events.empty() || !log.balanced()) {
      std::fprintf(stderr,
                   "J07 [ready-positive] allocations not balanced: "
                   "events=%zu alive=%d\n",
                   log.events.size(), log.alive);
      return 34;
    }
  }

#if defined(ASIO_MMSG_BACKEND_IOCP)
  // FJ04-R2: Slot-0 already succeeded in the kernel but not dispatched, then
  // destroyed without running or polling io. Uses the FJ03 fixture (steps
  // 1-4): independent event bound to the cancellation proxy's OVERLAPPED.
  // This group has its own allocation_log, target sequence, exclusive
  // resource destructor counter and dedicated handler that composes the
  // observed_slot forwarding with the tracked allocator. It does not reuse
  // the FJ02 ready-path logs.
  {
    struct slot0_resource {
      int* dtor_count;
      explicit slot0_resource(int* c) : dtor_count(c) {}
      slot0_resource(slot0_resource&& o) noexcept : dtor_count(o.dtor_count) {
        o.dtor_count = nullptr;
      }
      slot0_resource& operator=(slot0_resource&&) = delete;
      slot0_resource(const slot0_resource&) = delete;
      slot0_resource& operator=(const slot0_resource&) = delete;
      ~slot0_resource() {
        if (dtor_count)
          ++*dtor_count;
      }
    };
    struct slot0_destroy_handler {
      state* st = nullptr;
      slot_observation* obs = nullptr;
      asio::cancellation_slot real_slot;
      slot0_resource resource;
      slot0_destroy_handler(state* s, slot_observation* o,
                            asio::cancellation_slot slot, int* dtor)
          : st(s), obs(o), real_slot(slot), resource(dtor) {}
      using cancellation_slot_type = observed_slot;
      observed_slot get_cancellation_slot() const noexcept {
        return observed_slot{real_slot, obs};
      }
      void operator()(asio::error_code ec, std::size_t n) {
        ++st->calls;
        st->ec = ec;
        st->count = n;
      }
    };

    scoped_event ev;
    if (!ev.valid()) {
      std::fprintf(stderr,
                   "J07 [slot0-destroy] precondition: event not valid (handle "
                   "%p, low bit must be 0)\n",
                   static_cast<void*>(ev.h));
      return 30;
    }

    allocation_log log;
    slot_observation obs{};
    obs.event = ev.h;
    asio::cancellation_signal sig;
    state st3;
    std::array<std::array<char, 8>, 2> storage3{};
    std::array<recv_desc, 2> rx3{};
    rx3[0].buffers = asio::buffer(storage3[0]);
    rx3[1].buffers = asio::buffer(storage3[1]);
    // Preset sentinels; the preset source port must differ from the sender's
    // dynamic port, so a kernel write into the user source is detectable.
    rx3[0].bytes_transferred = 88;
    rx3[0].flags = 9;
    rx3[0].source = udp::endpoint(asio::ip::address_v4::loopback(), 9);
    rx3[1].bytes_transferred = 99;
    rx3[1].flags = 10;
    rx3[1].source = udp::endpoint(asio::ip::address_v4::loopback(), 10);
    const auto sentinel0 = rx3[0].source;
    const auto sentinel1 = rx3[1].source;
    std::size_t target_seq = 0;
    int dtor_count = 0;
    bool target_alive_before_exit = false;

    {
      asio::io_context io3;
      const udp::endpoint loopback3(asio::ip::address_v4::loopback(), 0);
      socket_t sender3(io3, loopback3);
      socket_t receiver3(io3, loopback3);
      udp_mmsg_view view3(receiver3);

      auto bound = asio::bind_allocator(
          tracking_allocator<char>{&log},
          slot0_destroy_handler(&st3, &obs, sig.slot(), &dtor_count));
      const std::size_t before = log.next_seq_number();

      // Empty queue: suspends in Slot-0 (one emplace, non-null address).
      view3.async_recvmmsg_from_some(rx3, bound);
      if (obs.emplaces != 1) {
        std::fprintf(stderr,
                     "J07 [slot0-destroy] expected exactly 1 emplace; got %d "
                     "calls=%d\n",
                     obs.emplaces, st3.calls);
        return 31;
      }
      if (obs.address == nullptr) {
        std::fprintf(stderr, "J07 [slot0-destroy] proxy address is null\n");
        return 32;
      }
      if (st3.calls != 0) {
        std::fprintf(stderr,
                     "J07 [slot0-destroy] callback ran at initiation "
                     "(calls=%d)\n",
                     st3.calls);
        return 33;
      }
      if (!log.unique_target_since(before, target_seq)) {
        std::fprintf(stderr,
                     "J07 [slot0-destroy] expected exactly one target op "
                     "allocation after seq %zu\n",
                     before);
        for (const auto& e : log.snapshot_events())
          std::fprintf(stderr,
                       "J07 [slot0-destroy]   seq=%zu bytes=%zu target=%d "
                       "freed=%d\n",
                       e.seq, e.bytes, e.target ? 1 : 0, e.freed ? 1 : 0);
        return 61;
      }
      obs.initial_wait = ::WaitForSingleObject(ev.h, 0);
      if (obs.initial_wait == WAIT_FAILED)
        obs.initial_error = ::GetLastError();
      if (obs.initial_wait != WAIT_TIMEOUT) {
        std::fprintf(stderr,
                     "J07 [slot0-destroy] expected initial wait "
                     "WAIT_TIMEOUT; got %s (%lu) error=%lu\n",
                     slot0_wait_name(obs.initial_wait),
                     static_cast<unsigned long>(obs.initial_wait),
                     static_cast<unsigned long>(obs.initial_error));
        return 34;
      }

      // Old packet: source port is the sender's dynamic port, different from
      // the preset source port 9.
      const std::array<char, 4> old_payload{'o', 'l', 'd', '!'};
      sender3.send_to(asio::buffer(old_payload), receiver3.local_endpoint());
      if (sender3.local_endpoint().port() == 9) {
        std::fprintf(stderr,
                     "J07 [slot0-destroy] precondition: sender port equals "
                     "preset port 9\n");
        return 35; // precondition: distinct source port
      }

      const SOCKET native = static_cast<SOCKET>(receiver3.native_handle());
      const bool kernel_ok = wait_slot0_success(native, obs, 4);
      dump_slot0_record("slot0-destroy", "after-query", 4, st3.calls, obs);
      if (!kernel_ok) {
        std::fprintf(stderr,
                     "J07 [slot0-destroy] kernel result rejected: reason=%s "
                     "expected_bytes=4 actual_bytes=%lu\n",
                     slot0_fail_reason(obs, 4),
                     static_cast<unsigned long>(obs.bytes));
        return 36;
      }
      if (st3.calls != 0) {
        std::fprintf(stderr,
                     "J07 [slot0-destroy] callback ran before destroy "
                     "(calls=%d)\n",
                     st3.calls);
        return 37; // kernel succeeded, user not dispatched
      }
      target_alive_before_exit = !log.is_freed(target_seq);
      if (!target_alive_before_exit) {
        std::fprintf(stderr,
                     "J07 [slot0-destroy] target seq=%zu already freed before "
                     "inner exit\n",
                     target_seq);
        return 62;
      }
      if (dtor_count != 0) {
        std::fprintf(stderr,
                     "J07 [slot0-destroy] resource destroyed early: "
                     "dtor_count=%d expected 0\n",
                     dtor_count);
        return 63;
      }
      if (asio::has_service<asio::detail::select_reactor>(io3)) {
        std::fprintf(stderr, "J07 [slot0-destroy] select_reactor present\n");
        return 64;
      }

      // Do not run or poll io; destroy the context with the op pending.
    }

    // Outside the inner scope, before the outer signal/event are destroyed:
    // target released, all allocations balanced, resource destructed once,
    // no callback, both slot snapshots unchanged.
    const bool target_freed_after_scope = log.is_freed(target_seq);
    const bool head_ok = (rx3[0].bytes_transferred == 88 && rx3[0].flags == 9 &&
                          rx3[0].source == sentinel0);
    const bool tail_ok = (rx3[1].bytes_transferred == 99 && rx3[1].flags == 10 &&
                          rx3[1].source == sentinel1);
    std::fprintf(stderr,
                 "J07 [slot0-destroy] after scope: target_seq=%zu "
                 "alive_before_exit=%d freed_after_scope=%d dtor_count=%d "
                 "calls 0->%d head=(%zu,%d,%u) head_ok=%d "
                 "tail=(%zu,%d,%u) tail_ok=%d alive=%d\n",
                 target_seq, target_alive_before_exit ? 1 : 0,
                 target_freed_after_scope ? 1 : 0, dtor_count, st3.calls,
                 rx3[0].bytes_transferred, static_cast<int>(rx3[0].flags),
                 rx3[0].source.port(), head_ok ? 1 : 0,
                 rx3[1].bytes_transferred, static_cast<int>(rx3[1].flags),
                 rx3[1].source.port(), tail_ok ? 1 : 0, log.alive);
    for (const auto& e : log.snapshot_events())
      std::fprintf(stderr,
                   "J07 [slot0-destroy]   seq=%zu bytes=%zu target=%d "
                   "freed=%d\n",
                   e.seq, e.bytes, e.target ? 1 : 0, e.freed ? 1 : 0);
    if (st3.calls != 0) {
      std::fprintf(stderr, "J07 [slot0-destroy] expected 0 callbacks; got %d\n",
                   st3.calls);
      return 38;
    }
    if (!head_ok) {
      std::fprintf(stderr,
                   "J07 [slot0-destroy] head sentinel changed: expected "
                   "(88,9,%u) got (%zu,%d,%u)\n",
                   sentinel0.port(), rx3[0].bytes_transferred,
                   static_cast<int>(rx3[0].flags), rx3[0].source.port());
      return 39;
    }
    if (!tail_ok) {
      std::fprintf(stderr,
                   "J07 [slot0-destroy] tail sentinel changed: expected "
                   "(99,10,%u) got (%zu,%d,%u)\n",
                   sentinel1.port(), rx3[1].bytes_transferred,
                   static_cast<int>(rx3[1].flags), rx3[1].source.port());
      return 40;
    }
    if (!target_alive_before_exit || !target_freed_after_scope) {
      std::fprintf(stderr,
                   "J07 [slot0-destroy] target lifetime wrong: "
                   "alive_before_exit=%d freed_after_scope=%d\n",
                   target_alive_before_exit ? 1 : 0,
                   target_freed_after_scope ? 1 : 0);
      return 65;
    }
    if (dtor_count != 1) {
      std::fprintf(stderr,
                   "J07 [slot0-destroy] resource dtor_count=%d expected 1\n",
                   dtor_count);
      return 66;
    }
    if (log.events.empty() || !log.balanced()) {
      std::fprintf(stderr,
                   "J07 [slot0-destroy] allocations not balanced: events=%zu "
                   "alive=%d\n",
                   log.events.size(), log.alive);
      return 67;
    }
  }
#endif

  return 0;
}

// FJ06-R3: shared initiation-time call check for J08. Both the Windows and
// the Linux normal branch copy the real handler state immediately after
// initiation returns and pass it here; the self-check below uses the same
// function, so a wrong formal condition cannot hide behind a passing sample.
inline bool j08_initiate_ok(int calls) noexcept { return calls == 0; }

// J08: suspend one packet, set non_blocking(false), then send one packet —
// completes immediately with 1 without waiting for a tail. Uses 32 slots so an
// erroneous extra read would be caught by the 31 tail sentinels.
// FJ06 follow-up: the observation record and cancellation signal live in the
// outer scope (same lifetime as st/storage/rx); the inner scope constructs
// only io_context, sockets and view. Every early return or exception unwinds
// the socket/context before the signal is destroyed.
int run_j08() {
  const udp::endpoint loopback(asio::ip::address_v4::loopback(), 0);

  state st;
  std::array<std::array<char, 8>, 32> storage{};
  std::array<recv_desc, 32> rx{};
  for (std::size_t i = 0; i < rx.size(); ++i) {
    rx[i].buffers = asio::buffer(storage[i]);
    rx[i].bytes_transferred = 100 + i;
    rx[i].flags = static_cast<asio::socket_base::message_flags>(20 + i);
    rx[i].source =
        udp::endpoint(asio::ip::address_v4::loopback(),
                      static_cast<unsigned short>(30 + i));
  }

#if defined(ASIO_MMSG_BACKEND_IOCP)
  // Windows self-check: the synthetic slot0 verdict must reject timeout,
  // wait failure, incomplete (996) and length mismatch.
  if (!slot0_verdict_self_check()) {
    std::fprintf(stderr, "J08 self-check: slot0 verdict accepted bad sample\n");
    return 40;
  }

  // Windows safe early-exit control: same fixture, suspend and confirm the
  // proxy was emplaced, then exit the inner scope without sending, running or
  // cancelling. Outer callback stays 0 and sentinels stay unchanged.
  {
    slot_observation obs{};
    obs.event = nullptr;
    asio::cancellation_signal sig;
    state early_st;
    std::array<std::array<char, 8>, 2> early_storage{};
    std::array<recv_desc, 2> early_rx{};
    early_rx[0].buffers = asio::buffer(early_storage[0]);
    early_rx[1].buffers = asio::buffer(early_storage[1]);
    early_rx[0].bytes_transferred = 100;
    early_rx[0].flags = 60;
    early_rx[1].bytes_transferred = 101;
    early_rx[1].flags = 61;
    early_rx[0].source = udp::endpoint(asio::ip::address_v4::loopback(), 30);
    early_rx[1].source = udp::endpoint(asio::ip::address_v4::loopback(), 31);
    const auto early_src0 = early_rx[0].source;
    const auto early_src1 = early_rx[1].source;
    {
      asio::io_context io;
      socket_t receiver(io, loopback);
      udp_mmsg_view view(receiver);
      observed_handler oh;
      oh.st = &early_st;
      oh.obs = &obs;
      oh.real_slot = sig.slot();
      view.async_recvmmsg_from_some(early_rx, oh);
      if (obs.emplaces != 1 || obs.address == nullptr) {
        std::fprintf(stderr,
                     "J08 [early-exit] proxy not installed: emplaces=%d "
                     "address=%p\n",
                     obs.emplaces, static_cast<void*>(obs.address));
        return 41;
      }
      if (early_st.calls != 0) {
        std::fprintf(stderr,
                     "J08 [early-exit] callback ran before inner exit\n");
        return 42;
      }
      if (asio::has_service<asio::detail::select_reactor>(io)) {
        std::fprintf(stderr, "J08 [early-exit] select_reactor present\n");
        return 43;
      }
      // Exit inner scope with the op suspended: socket/context are cleaned up
      // before the outer signal, observation and descriptors are destroyed.
    }
    std::fprintf(stderr,
                 "J08 [early-exit] after inner exit: calls=%d "
                 "slot0=(bytes=%zu flags=%d src=%u) "
                 "slot1=(bytes=%zu flags=%d src=%u)\n",
                 early_st.calls, early_rx[0].bytes_transferred,
                 static_cast<int>(early_rx[0].flags),
                 early_rx[0].source.port(), early_rx[1].bytes_transferred,
                 static_cast<int>(early_rx[1].flags),
                 early_rx[1].source.port());
    if (early_st.calls != 0) {
      std::fprintf(stderr,
                   "J08 [early-exit] expected 0 callbacks; got calls=%d\n",
                   early_st.calls);
      return 44;
    }
    if (early_rx[0].bytes_transferred != 100 || early_rx[0].flags != 60 ||
        early_rx[0].source != early_src0 ||
        early_rx[1].bytes_transferred != 101 || early_rx[1].flags != 61 ||
        early_rx[1].source != early_src1) {
      std::fprintf(stderr,
                   "J08 [early-exit] sentinel changed: expected "
                   "slot0=(100,60,%u) slot1=(101,61,%u) got "
                   "slot0=(%zu,%d,%u) slot1=(%zu,%d,%u)\n",
                   early_src0.port(), early_src1.port(),
                   early_rx[0].bytes_transferred,
                   static_cast<int>(early_rx[0].flags),
                   early_rx[0].source.port(), early_rx[1].bytes_transferred,
                   static_cast<int>(early_rx[1].flags),
                   early_rx[1].source.port());
      return 45;
    }
  }
#endif

  // Normal J08: outer observation record/signal, inner io/socket/view.
#if defined(ASIO_MMSG_BACKEND_IOCP)
  slot_observation obs{};
  obs.event = nullptr;
  asio::cancellation_signal sig;
#endif
  int normal_calls = 0;
  int calls_after_start = -1;
  asio::error_code normal_ec;
  std::size_t normal_count = 0;
  bool normal_in_io = false;
  // FJ06-R3 validator self-check: the same shared j08_initiate_ok used by the
  // formal branches must reject calls=1 and accept calls=0.
  {
    const bool reject_one = j08_initiate_ok(1);
    const bool accept_zero = j08_initiate_ok(0);
    std::fprintf(stderr,
                 "J08 [initiate-selfcheck] calls=1 accepted=%d (expected 0) "
                 "calls=0 accepted=%d (expected 1)\n",
                 reject_one ? 1 : 0, accept_zero ? 1 : 0);
    if (reject_one || !accept_zero) {
      std::fprintf(stderr,
                   "J08 [initiate-selfcheck] validator mismatch: expected "
                   "reject(calls=1) and accept(calls=0)\n");
      return 46;
    }
  }
  {
    asio::io_context io;
    socket_t sender(io, loopback);
    socket_t receiver(io, loopback);
    udp_mmsg_view view(receiver);

    auto normal_handler = [&](asio::error_code ec, std::size_t n) {
      ++normal_calls;
      normal_ec = ec;
      normal_count = n;
      normal_in_io = io.get_executor().running_in_this_thread() != 0;
    };
#if defined(ASIO_MMSG_BACKEND_IOCP)
    // Windows: reuse only the FJ03 address capture (event == nullptr: no
    // hEvent write, no wait, no query) to prove Slot-0 entry.
    observed_handler oh;
    oh.st = &st;
    oh.obs = &obs;
    oh.real_slot = sig.slot();

    view.async_recvmmsg_from_some(rx, oh);
    calls_after_start = st.calls;
    if (!j08_initiate_ok(calls_after_start)) {
      std::fprintf(stderr,
                   "J08 [normal:windows] expected calls=0 immediately after "
                   "initiation; got %d\n",
                   calls_after_start);
      return 1;
    }
    if (obs.emplaces != 1) {
      std::fprintf(stderr, "J08 [normal] emplaces=%d expected 1\n",
                   obs.emplaces);
      return 10;
    }
    if (obs.address == nullptr) {
      std::fprintf(stderr, "J08 [normal] proxy address is null\n");
      return 11;
    }
    // Windows: internal non-blocking is true right after initiation.
    if (!receiver.native_non_blocking()) {
      std::fprintf(stderr, "J08 [normal] native_non_blocking false after "
                           "initiation\n");
      return 12;
    }
#else
    view.async_recvmmsg_from_some(rx, normal_handler);
    calls_after_start = normal_calls;
    if (!j08_initiate_ok(calls_after_start)) {
      std::fprintf(stderr,
                   "J08 [normal:linux] expected calls=0 immediately after "
                   "initiation; got %d\n",
                   calls_after_start);
      return 1;
    }
#endif

    // Clear the non-blocking mode on the same serial thread; must succeed.
    asio::error_code ec;
    receiver.non_blocking(false, ec);
    if (ec) {
      std::fprintf(stderr, "J08 [normal] non_blocking(false) failed: %s\n",
                   mmsg_test::ec_text(ec).c_str());
      return 13;
    }
    if (receiver.non_blocking()) {
      std::fprintf(stderr, "J08 [normal] non_blocking() still true\n");
      return 14;
    }
#if defined(ASIO_MMSG_BACKEND_IOCP)
    // Windows: internal non-blocking state is also cleared (Asio state, not a
    // separate kernel query).
    if (receiver.native_non_blocking()) {
      std::fprintf(stderr,
                   "J08 [normal] native_non_blocking still true after "
                   "clearing\n");
      return 15;
    }
#endif

    // Send exactly one packet; the pending Slot-0 op completes with 1 without
    // waiting for a tail.
    const std::array<char, 2> payload{'n', 'b'};
    asio::post(io, [&] {
      sender.send_to(asio::buffer(payload), receiver.local_endpoint());
    });
    io.run();
#if defined(ASIO_MMSG_BACKEND_IOCP)
    if (st.calls != 1 || st.ec || st.count != 1) {
      std::fprintf(stderr,
                   "J08 [normal] expected once ({},1); got calls=%d ec=%s "
                   "n=%zu\n",
                   st.calls, mmsg_test::ec_text(st.ec).c_str(), st.count);
      return 2;
    }
#else
    if (normal_calls != 1 || normal_ec || normal_count != 1) {
      std::fprintf(stderr,
                   "J08 [normal] expected once ({},1); got calls=%d ec=%s "
                   "n=%zu\n",
                   normal_calls, mmsg_test::ec_text(normal_ec).c_str(),
                   normal_count);
      return 2;
    }
#endif
    // First slot committed: actual length, flags cleared, source and payload.
    if (rx[0].bytes_transferred != 2 || rx[0].flags != 0) {
      std::fprintf(stderr, "J08 [normal] first slot bytes=%zu flags=%d\n",
                   rx[0].bytes_transferred, static_cast<int>(rx[0].flags));
      return 16;
    }
    if (rx[0].source != sender.local_endpoint()) {
      std::fprintf(stderr,
                   "J08 [normal] source port=%u expected=%u\n",
                   rx[0].source.port(), sender.local_endpoint().port());
      return 17;
    }
    if (storage[0][0] != 'n' || storage[0][1] != 'b') {
      std::fprintf(stderr, "J08 [normal] payload mismatch\n");
      return 18;
    }
    // All 31 tail sentinels unchanged.
    for (std::size_t i = 1; i < rx.size(); ++i) {
      if (rx[i].bytes_transferred != 100 + i ||
          rx[i].flags != static_cast<asio::socket_base::message_flags>(20 + i) ||
          rx[i].source !=
              udp::endpoint(asio::ip::address_v4::loopback(),
                            static_cast<unsigned short>(30 + i))) {
        std::fprintf(stderr,
                     "J08 [normal] tail slot %zu changed: bytes=%zu flags=%d "
                     "port=%u\n",
                     i, rx[i].bytes_transferred,
                     static_cast<int>(rx[i].flags), rx[i].source.port());
        return 19;
      }
    }

#if defined(ASIO_MMSG_BACKEND_IOCP)
    if (asio::has_service<asio::detail::select_reactor>(io)) {
      std::fprintf(stderr, "J08 [normal] select_reactor present\n");
      return 3;
    }
    std::fprintf(stderr,
                 "J08 [normal] calls_after_start=%d calls=%d first=(%s,%zu) "
                 "src=%u bytes=%zu flags=%d content=%.2s tails_checked=31\n",
                 calls_after_start, st.calls, mmsg_test::ec_text(st.ec).c_str(),
                 st.count, rx[0].source.port(), rx[0].bytes_transferred,
                 static_cast<int>(rx[0].flags), storage[0].data());
#else
    std::fprintf(stderr,
                 "J08 [normal] calls_after_start=%d calls=%d first=(%s,%zu) "
                 "src=%u bytes=%zu flags=%d content=%.2s tails_checked=31\n",
                 calls_after_start, normal_calls,
                 mmsg_test::ec_text(normal_ec).c_str(), normal_count,
                 rx[0].source.port(), rx[0].bytes_transferred,
                 static_cast<int>(rx[0].flags), storage[0].data());
#endif
  }

  return 0;
}

// J09: pending read then sequenced new packets — both directions independent;
// a later read still works.
int run_j09() {
  asio::io_context io;
  const udp::endpoint loopback(asio::ip::address_v4::loopback(), 0);
  socket_t sender(io, loopback);
  socket_t receiver(io, loopback);
  udp_mmsg_view view(receiver);

  // Suspend a read, then send sequenced packets.
  std::array<char, 8> storage{};
  std::array<recv_desc, 1> rx{};
  rx[0].buffers = asio::buffer(storage);
  state st;
  view.async_recvmmsg_from_some(rx, handler{&st});
  if (st.calls != 0)
    return 1;

  const std::array<char, 1> p1{'1'};
  const std::array<char, 1> p2{'2'};
  asio::post(io, [&] {
    sender.send_to(asio::buffer(p1), receiver.local_endpoint());
    sender.send_to(asio::buffer(p2), receiver.local_endpoint());
  });
  io.run();
  if (st.calls != 1 || st.ec || st.count != 1)
    return 2;
  if (rx[0].bytes_transferred != 1 || storage[0] != '1')
    return 3;

  // The second packet remains and a later read receives it.
  io.restart();
  std::array<char, 8> storage2{};
  std::array<recv_desc, 1> rx2{};
  rx2[0].buffers = asio::buffer(storage2);
  state st2;
  view.async_recvmmsg_from_some(rx2, handler{&st2});
  io.run();
  if (st2.calls != 1 || st2.ec || st2.count != 1)
    return 4;
  if (rx2[0].bytes_transferred != 1 || storage2[0] != '2')
    return 5;

#if defined(ASIO_MMSG_BACKEND_IOCP)
  // FJ03-R2: observe Slot-0 completion through an independent event bound to
  // the cancellation proxy's OVERLAPPED before submission, while keeping
  // native Asio IOCP dispatch intact. The shared read-only record printer
  // (dump_slot0_record) reports the copied observation for every step.
  if (!slot0_verdict_self_check()) {
    std::fprintf(stderr,
                 "J09 self-check: slot0 verdict accepted bad sample "
                 "(expected rejection of timeout/wait-fail/996/wrong-len)\n");
    return 59;
  }
  {
    scoped_event ev;
    if (!ev.valid()) {
      std::fprintf(stderr,
                   "J09 [slot0-dispatch] precondition: event not valid "
                   "(handle %p, low bit must be 0)\n",
                   static_cast<void*>(ev.h));
      return 6;
    }

    slot_observation obs{};
    obs.event = ev.h;
    asio::cancellation_signal sig;
    state st3;
    std::array<std::array<char, 8>, 2> storage3{};
    std::array<recv_desc, 2> rx3{};
    rx3[0].buffers = asio::buffer(storage3[0]);
    rx3[1].buffers = asio::buffer(storage3[1]);
    // Non-zero tail sentinels: only one datagram was sent, so the tail must
    // keep all three fields.
    rx3[1].bytes_transferred = 66;
    rx3[1].flags = 7;
    rx3[1].source = udp::endpoint(asio::ip::address_v4::loopback(), 1234);
    const auto tail_src3 = rx3[1].source;

    {
      asio::io_context io3;
      const udp::endpoint loopback3(asio::ip::address_v4::loopback(), 0);
      socket_t sender3(io3, loopback3);
      socket_t receiver3(io3, loopback3);
      udp_mmsg_view view3(receiver3);

      observed_handler oh;
      oh.st = &st3;
      oh.obs = &obs;
      oh.real_slot = sig.slot();

      // Step 3: single-threaded, empty queue, two-slot read suspends.
      view3.async_recvmmsg_from_some(rx3, oh);
      if (obs.emplaces != 1) {
        std::fprintf(stderr,
                     "J09 [slot0-dispatch] expected exactly 1 emplace; got %d "
                     "calls=%d\n",
                     obs.emplaces, st3.calls);
        return 7;
      }
      if (obs.address == nullptr) {
        std::fprintf(stderr, "J09 [slot0-dispatch] proxy address is null\n");
        return 8;
      }
      if (st3.calls != 0) {
        std::fprintf(stderr,
                     "J09 [slot0-dispatch] callback ran at initiation "
                     "(calls=%d)\n",
                     st3.calls);
        return 9;
      }
      // Event initially non-signaled (wait with 0 timeout is not a dequeue).
      obs.initial_wait = ::WaitForSingleObject(ev.h, 0);
      if (obs.initial_wait == WAIT_FAILED)
        obs.initial_error = ::GetLastError();
      if (obs.initial_wait != WAIT_TIMEOUT) {
        std::fprintf(stderr,
                     "J09 [slot0-dispatch] expected initial wait "
                     "WAIT_TIMEOUT; got %s (%lu) error=%lu\n",
                     slot0_wait_name(obs.initial_wait),
                     static_cast<unsigned long>(obs.initial_wait),
                     static_cast<unsigned long>(obs.initial_error));
        return 10;
      }

      // Step 4: send one known non-empty, non-truncating packet; the kernel
      // completes the Slot-0 receive and signals the event.
      const std::array<char, 4> old_payload{'o', 'l', 'd', '!'};
      sender3.send_to(asio::buffer(old_payload), receiver3.local_endpoint());

      const SOCKET native = static_cast<SOCKET>(receiver3.native_handle());
      const bool slot0_ok = wait_slot0_success(native, obs, 4);
      dump_slot0_record("slot0-dispatch", "after-query", 4, st3.calls, obs);
      if (!slot0_ok) {
        std::fprintf(stderr,
                     "J09 [slot0-dispatch] kernel result rejected: reason=%s "
                     "expected_bytes=4 actual_bytes=%lu\n",
                     slot0_fail_reason(obs, 4),
                     static_cast<unsigned long>(obs.bytes));
        return 11;
      }
      // Kernel success and user still not dispatched.
      if (st3.calls != 0) {
        std::fprintf(stderr,
                     "J09 [slot0-dispatch] callback ran before io.run "
                     "(calls=%d)\n",
                     st3.calls);
        return 12;
      }

      // Step 5 (FJ03 positive): let Asio dispatch natively, once.
      io3.run();
      if (st3.calls != 1 || st3.ec || st3.count != 1) {
        std::fprintf(stderr,
                     "J09 [slot0-dispatch] expected once ({},1); got calls=%d "
                     "ec=%s n=%zu\n",
                     st3.calls, mmsg_test::ec_text(st3.ec).c_str(),
                     st3.count);
        return 13;
      }
      if (rx3[0].bytes_transferred != 4 ||
          std::string_view(storage3[0].data(), 4) != "old!") {
        std::fprintf(stderr,
                     "J09 [slot0-dispatch] head mismatch: expected (4,\"old!\") "
                     "got (%zu,\"%.4s\")\n",
                     rx3[0].bytes_transferred, storage3[0].data());
        return 14;
      }
      if (rx3[0].source != sender3.local_endpoint()) {
        std::fprintf(stderr,
                     "J09 [slot0-dispatch] source port=%u expected=%u\n",
                     rx3[0].source.port(), sender3.local_endpoint().port());
        return 15;
      }
      // Tail slot untouched: only one datagram was received.
      if (rx3[1].bytes_transferred != 66 || rx3[1].flags != 7 ||
          rx3[1].source != tail_src3) {
        std::fprintf(stderr,
                     "J09 [slot0-dispatch] tail sentinel changed: expected "
                     "(66,7,%u) got (%zu,%d,%u)\n",
                     tail_src3.port(), rx3[1].bytes_transferred,
                     static_cast<int>(rx3[1].flags), rx3[1].source.port());
        return 16;
      }
      if (asio::has_service<asio::detail::select_reactor>(io3)) {
        std::fprintf(stderr, "J09 [slot0-dispatch] select_reactor present\n");
        return 17;
      }
      std::fprintf(stderr,
                   "J09 [slot0-dispatch] final calls=1 ec=ok n=1 src=%u "
                   "head_bytes=4 head_flags=%d head_ok=1 tail_ok=1\n",
                   rx3[0].source.port(), static_cast<int>(rx3[0].flags));
      // Inner socket/context already destroyed here; outer event/signal live on.
    }
  }

  // FJ05-R2: old handle completed in the kernel, then close -> open(v4) ->
  // bind(loopback:0) on the SAME socket object, send a new packet from a
  // distinct sender and confirm it is readable (bounded, non-consuming) only
  // then io.run(). The old operation must report only the old packet and
  // never consume the new one. A local validator (reopen_result_ok)
  // compares the full value snapshot and is self-checked with swapped
  // sources, cleared tail and non-zero head flags.
  {
    struct reopen_snapshot {
      udp::endpoint old_sender_ep{};
      udp::endpoint new_sender_ep{};
      std::size_t head_bytes = 0;
      int head_flags = -1;
      std::array<char, 3> head_content{};
      udp::endpoint head_source{};
      std::size_t tail_bytes = 0;
      int tail_flags = -1;
      udp::endpoint tail_source{};
      std::size_t new_bytes = 0;
      std::array<char, 5> new_content{};
      udp::endpoint new_source{};
      asio::error_code second_read_ec{};
    };
    auto reopen_result_ok = [](const reopen_snapshot& r) {
      if (r.old_sender_ep == r.new_sender_ep)
        return false;
      if (r.head_bytes != 3 || r.head_flags != 0 ||
          std::string_view(r.head_content.data(), 3) != "old" ||
          r.head_source != r.old_sender_ep)
        return false;
      if (r.tail_bytes != 77 || r.tail_flags != 8 ||
          r.tail_source !=
              udp::endpoint(asio::ip::address_v4::loopback(), 4321))
        return false;
      if (r.new_bytes != 5 ||
          std::string_view(r.new_content.data(), 5) != "new!?" ||
          r.new_source != r.new_sender_ep)
        return false;
      return r.second_read_ec == asio::error::would_block;
    };
    const udp::endpoint loopback5(asio::ip::address_v4::loopback(), 0);
    reopen_snapshot good{};
    good.old_sender_ep = udp::endpoint(asio::ip::address_v4::loopback(), 51001);
    good.new_sender_ep = udp::endpoint(asio::ip::address_v4::loopback(), 51002);
    good.head_bytes = 3;
    good.head_flags = 0;
    good.head_content = {'o', 'l', 'd'};
    good.head_source = good.old_sender_ep;
    good.tail_bytes = 77;
    good.tail_flags = 8;
    good.tail_source = udp::endpoint(asio::ip::address_v4::loopback(), 4321);
    good.new_bytes = 5;
    good.new_content = {'n', 'e', 'w', '!', '?'};
    good.new_source = good.new_sender_ep;
    good.second_read_ec = asio::error::would_block;
    if (!reopen_result_ok(good)) {
      std::fprintf(stderr,
                   "J09 [slot0-reopen-selfcheck] valid snapshot rejected\n");
      return 70;
    }
    {
      reopen_snapshot swapped = good;
      std::swap(swapped.head_source, swapped.new_source);
      if (reopen_result_ok(swapped)) {
        std::fprintf(stderr,
                     "J09 [slot0-reopen-selfcheck] swapped A/B snapshot "
                     "accepted (expected reject)\n");
        return 71;
      }
    }
    {
      reopen_snapshot cleared_tail = good;
      cleared_tail.tail_bytes = 0;
      cleared_tail.tail_flags = 0;
      cleared_tail.tail_source = udp::endpoint{};
      if (reopen_result_ok(cleared_tail)) {
        std::fprintf(stderr,
                     "J09 [slot0-reopen-selfcheck] cleared-tail snapshot "
                     "accepted (expected reject)\n");
        return 72;
      }
    }
    {
      reopen_snapshot bad_head_flags = good;
      bad_head_flags.head_flags = 1;
      if (reopen_result_ok(bad_head_flags)) {
        std::fprintf(stderr,
                     "J09 [slot0-reopen-selfcheck] non-zero head flags "
                     "snapshot accepted (expected reject)\n");
        return 73;
      }
    }
    {
      reopen_snapshot bad_second_read = good;
      bad_second_read.second_read_ec = asio::error_code();
      if (reopen_result_ok(bad_second_read)) {
        std::fprintf(stderr,
                     "J09 [slot0-reopen-selfcheck] non-would_block second read "
                     "accepted (expected reject)\n");
        return 74;
      }
    }

    scoped_event ev;
    if (!ev.valid()) {
      std::fprintf(stderr,
                   "J09 [slot0-reopen] precondition: event not valid "
                   "(handle %p, low bit must be 0)\n",
                   static_cast<void*>(ev.h));
      return 40;
    }

    slot_observation obs{};
    obs.event = ev.h;
    asio::cancellation_signal sig;
    state st4;
    std::array<std::array<char, 8>, 2> storage4{};
    std::array<recv_desc, 2> rx4{};
    rx4[0].buffers = asio::buffer(storage4[0]);
    rx4[1].buffers = asio::buffer(storage4[1]);
    // Head preset non-zero flags/bytes so the commit must clear flags to 0;
    // tail carries non-zero three-field sentinels with a distinct source.
    rx4[0].bytes_transferred = 44;
    rx4[0].flags = 9;
    rx4[0].source = udp::endpoint(asio::ip::address_v4::loopback(), 4320);
    rx4[1].bytes_transferred = 77;
    rx4[1].flags = 8;
    rx4[1].source = udp::endpoint(asio::ip::address_v4::loopback(), 4321);
    const auto tail_src4 = rx4[1].source;

    {
      asio::io_context io4;
      socket_t old_sender(io4, loopback5);
      socket_t new_sender(io4, loopback5);
      socket_t receiver4(io4, loopback5);
      udp_mmsg_view view4(receiver4);
      const udp::endpoint old_sender_ep = old_sender.local_endpoint();
      const udp::endpoint new_sender_ep = new_sender.local_endpoint();
      if (old_sender_ep.port() == new_sender_ep.port()) {
        std::fprintf(stderr,
                     "J09 [slot0-reopen] precondition: senders share port "
                     "%u (expected distinct A/B ports)\n",
                     old_sender_ep.port());
        return 60;
      }

      observed_handler oh;
      oh.st = &st4;
      oh.obs = &obs;
      oh.real_slot = sig.slot();

      // Suspend a two-slot read (empty queue) and confirm Slot-0 entry.
      view4.async_recvmmsg_from_some(rx4, oh);
      if (obs.emplaces != 1) {
        std::fprintf(stderr,
                     "J09 [slot0-reopen] expected exactly 1 emplace; got %d "
                     "calls=%d\n",
                     obs.emplaces, st4.calls);
        return 41;
      }
      if (obs.address == nullptr) {
        std::fprintf(stderr, "J09 [slot0-reopen] proxy address is null\n");
        return 42;
      }
      if (st4.calls != 0) {
        std::fprintf(stderr,
                     "J09 [slot0-reopen] callback ran at initiation "
                     "(calls=%d)\n",
                     st4.calls);
        return 43;
      }
      obs.initial_wait = ::WaitForSingleObject(ev.h, 0);
      if (obs.initial_wait == WAIT_FAILED)
        obs.initial_error = ::GetLastError();
      if (obs.initial_wait != WAIT_TIMEOUT) {
        std::fprintf(stderr,
                     "J09 [slot0-reopen] expected initial wait WAIT_TIMEOUT; "
                     "got %s (%lu) error=%lu\n",
                     slot0_wait_name(obs.initial_wait),
                     static_cast<unsigned long>(obs.initial_wait),
                     static_cast<unsigned long>(obs.initial_error));
        return 44;
      }

      // Old packet: 3 bytes from old_sender (A).
      const std::array<char, 3> old_payload{'o', 'l', 'd'};
      old_sender.send_to(asio::buffer(old_payload),
                         receiver4.local_endpoint());
      const SOCKET native = static_cast<SOCKET>(receiver4.native_handle());
      const bool slot0_ok = wait_slot0_success(native, obs, 3);
      dump_slot0_record("slot0-reopen", "after-query", 3, st4.calls, obs);
      if (!slot0_ok) {
        std::fprintf(stderr,
                     "J09 [slot0-reopen] kernel result rejected: reason=%s "
                     "expected_bytes=3 actual_bytes=%lu\n",
                     slot0_fail_reason(obs, 3),
                     static_cast<unsigned long>(obs.bytes));
        return 45;
      }
      if (st4.calls != 0) {
        std::fprintf(stderr,
                     "J09 [slot0-reopen] callback ran before reopen "
                     "(calls=%d)\n",
                     st4.calls);
        return 46;
      }

      // Reopen the same socket object on a new dynamic port; record each ec.
      asio::error_code ec;
      receiver4.close(ec);
      if (ec) {
        std::fprintf(stderr, "J09 [slot0-reopen] close failed: %s\n",
                     mmsg_test::ec_text(ec).c_str());
        return 47;
      }
      receiver4.open(udp::v4(), ec);
      if (ec) {
        std::fprintf(stderr, "J09 [slot0-reopen] open(v4) failed: %s\n",
                     mmsg_test::ec_text(ec).c_str());
        return 48;
      }
      receiver4.bind(loopback5, ec);
      if (ec) {
        std::fprintf(stderr, "J09 [slot0-reopen] bind(loopback:0) failed: %s\n",
                     mmsg_test::ec_text(ec).c_str());
        return 49;
      }
      // No longer using the old view or old OVERLAPPED after this point.
      const udp::endpoint reopened = receiver4.local_endpoint();

      // Send a new packet from the distinct sender B and confirm readable
      // with a bounded (2 s) non-consuming check before driving io.
      const std::array<char, 5> new_payload{'n', 'e', 'w', '!', '?'};
      new_sender.send_to(asio::buffer(new_payload), reopened);
      const auto avail_deadline =
          std::chrono::steady_clock::now() + std::chrono::milliseconds(2000);
      std::size_t avail = 0;
      asio::error_code avail_ec;
      do {
        avail = receiver4.available(avail_ec);
        if (avail_ec || avail != 0)
          break;
        std::this_thread::yield();
      } while (std::chrono::steady_clock::now() < avail_deadline);
      if (avail_ec || avail == 0) {
        std::fprintf(stderr,
                     "J09 [slot0-reopen] precondition: new packet not readable "
                     "(available=%zu ec=%s)\n",
                     avail, mmsg_test::ec_text(avail_ec).c_str());
        return 50;
      }

      // Now let Asio dispatch the old operation: it must deliver only the old
      // packet.
      io4.run();
      if (st4.calls != 1 || st4.ec || st4.count != 1) {
        std::fprintf(stderr,
                     "J09 [slot0-reopen] expected once ({},1); got calls=%d "
                     "ec=%s n=%zu\n",
                     st4.calls, mmsg_test::ec_text(st4.ec).c_str(),
                     st4.count);
        return 51;
      }
      if (rx4[0].bytes_transferred != 3 ||
          std::string_view(storage4[0].data(), 3) != "old") {
        std::fprintf(stderr,
                     "J09 [slot0-reopen] head mismatch: expected (3,\"old\") "
                     "got (%zu,\"%.3s\")\n",
                     rx4[0].bytes_transferred, storage4[0].data());
        return 52;
      }
      if (rx4[0].source != old_sender_ep) {
        std::fprintf(stderr,
                     "J09 [slot0-reopen] head source port=%u expected A=%u\n",
                     rx4[0].source.port(), old_sender_ep.port());
        return 53;
      }
      // Tail slot keeps all three sentinel fields.
      if (rx4[1].bytes_transferred != 77 || rx4[1].flags != 8 ||
          rx4[1].source != tail_src4) {
        std::fprintf(stderr,
                     "J09 [slot0-reopen] tail sentinel changed: expected "
                     "(77,8,%u) got (%zu,%d,%u)\n",
                     tail_src4.port(), rx4[1].bytes_transferred,
                     static_cast<int>(rx4[1].flags), rx4[1].source.port());
        return 54;
      }
      // The old operation must not have consumed the new packet: native
      // non-blocking receive_from still gets it from B.
      receiver4.non_blocking(true);
      std::array<char, 8> probe_buf{};
      udp::endpoint probe_from;
      asio::error_code probe_ec;
      auto got = receiver4.receive_from(asio::buffer(probe_buf), probe_from, 0,
                                        probe_ec);
      // A second native read must find nothing.
      std::array<char, 8> empty_buf{};
      udp::endpoint empty_from;
      asio::error_code empty_ec = asio::error::invalid_argument;
      if (!probe_ec) {
        receiver4.receive_from(asio::buffer(empty_buf), empty_from, 0,
                               empty_ec);
      }

      reopen_snapshot actual{};
      actual.old_sender_ep = old_sender_ep;
      actual.new_sender_ep = new_sender_ep;
      actual.head_bytes = rx4[0].bytes_transferred;
      actual.head_flags = static_cast<int>(rx4[0].flags);
      for (std::size_t i = 0; i < 3; ++i)
        actual.head_content[i] = storage4[0][i];
      actual.head_source = rx4[0].source;
      actual.tail_bytes = rx4[1].bytes_transferred;
      actual.tail_flags = static_cast<int>(rx4[1].flags);
      actual.tail_source = rx4[1].source;
      actual.new_bytes = got;
      for (std::size_t i = 0; i < 5 && i < got; ++i)
        actual.new_content[i] = probe_buf[i];
      actual.new_source = probe_from;
      actual.second_read_ec = probe_ec ? probe_ec : empty_ec;
      const bool ok = reopen_result_ok(actual);
      std::fprintf(stderr,
                   "J09 [slot0-reopen] snapshot: calls=%d ec=%s n=%zu "
                   "A=%u B=%u head=(bytes=%zu flags=%d src=%u content=%.3s) "
                   "tail=(bytes=%zu flags=%d src=%u) "
                   "new=(bytes=%zu src=%u content=%.5s) second_read_ec=%s "
                   "reopen_ok=%d\n",
                   st4.calls, mmsg_test::ec_text(st4.ec).c_str(), st4.count,
                   old_sender_ep.port(), new_sender_ep.port(),
                   actual.head_bytes, actual.head_flags,
                   actual.head_source.port(), actual.head_content.data(),
                   actual.tail_bytes, actual.tail_flags,
                   actual.tail_source.port(), actual.new_bytes,
                   actual.new_source.port(), actual.new_content.data(),
                   mmsg_test::ec_text(actual.second_read_ec).c_str(),
                   ok ? 1 : 0);
      if (!ok) {
        std::fprintf(stderr,
                     "J09 [slot0-reopen] snapshot rejected: probe_ec=%s "
                     "empty_ec=%s\n",
                     mmsg_test::ec_text(probe_ec).c_str(),
                     mmsg_test::ec_text(empty_ec).c_str());
        if (probe_ec)
          return 55;
        return 58;
      }
      if (asio::has_service<asio::detail::select_reactor>(io4)) {
        std::fprintf(stderr, "J09 [slot0-reopen] select_reactor present\n");
        return 58;
      }
    }
  }
#endif

  return 0;
}

} // namespace

int main(int argc, char** argv) {
  if (argc != 2)
    return 2;
  const std::string_view id(argv[1]);
  if (id == "J01")
    return run_j01();
  if (id == "J02")
    return run_j02();
  if (id == "J03")
    return run_j03();
  if (id == "J04")
    return run_j04();
  if (id == "J05")
    return run_j05();
  if (id == "J06")
    return run_j06();
  if (id == "J07")
    return run_j07();
  if (id == "J08")
    return run_j08();
  if (id == "J09")
    return run_j09();
  return 1;
}
