#include <mmsg/detail/win_iocp/win_iocp_mmsg_service.hpp>
#include <mmsg/detail/socket_service_bridge.hpp>
#include "support.hpp"
#include <asio/any_io_executor.hpp>
#include <asio/bind_immediate_executor.hpp>
#include <asio/buffer.hpp>
#include <asio/cancellation_signal.hpp>
#include <asio/executor_work_guard.hpp>
#include <asio/io_context.hpp>
#include <asio/ip/udp.hpp>
#include <array>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <vector>

#if !defined(ASIO_MMSG_BACKEND_IOCP)
# error "iocp_ops.cpp is Windows IOCP only"
#endif

namespace {

using asio::ip::udp;
using asio::mmsg::detail::kind;
using asio::mmsg::detail::outcome;
using asio::mmsg::detail::socket_probe;
using asio::mmsg::detail::win_iocp_mmsg_op;
using asio::mmsg::detail::win_iocp_mmsg_service;
using socket_t = asio::basic_datagram_socket<udp, asio::any_io_executor>;
namespace SO = asio::detail::socket_ops;

template <class S>
auto& obj_of(S& s) {
  return socket_probe<udp, asio::any_io_executor>::object(s);
}

static inline std::atomic<int> g_frees{0};

template <class T>
struct counting_allocator {
  using value_type = T;
  counting_allocator() = default;
  template <class U>
  counting_allocator(const counting_allocator<U>&) noexcept {}
  T* allocate(std::size_t n) {
    return static_cast<T*>(std::malloc(n * sizeof(T)));
  }
  void deallocate(T* p, std::size_t) noexcept {
    ++g_frees;
    std::free(p);
  }
  template <class U>
  bool operator==(const counting_allocator<U>&) const noexcept {
    return true;
  }
  template <class U>
  bool operator!=(const counting_allocator<U>&) const noexcept {
    return false;
  }
};

struct record_state {
  int calls = 0;
  asio::error_code ec{};
  std::size_t count = 0;
  int frees_at_call = -1;
};

struct recording_handler {
  using allocator_type = counting_allocator<char>;
  record_state* state = nullptr;
  explicit recording_handler(record_state* s = nullptr) : state(s) {}
  void operator()(asio::error_code ec, std::size_t n) const {
    ++state->calls;
    state->ec = ec;
    state->count = n;
    state->frees_at_call = g_frees.load();
  }
  allocator_type get_allocator() const noexcept { return {}; }
};

using executor_type = asio::io_context::executor_type;
using recv_desc = asio::mmsg::recv_from_message<udp::endpoint>;
using send_desc = asio::mmsg::send_to_message<udp::endpoint>;

template <class Handler, class E = executor_type>
using recv_op = win_iocp_mmsg_op<kind::recv_from, recv_desc, Handler, E>;
template <class Handler, class E = executor_type>
using send_op = win_iocp_mmsg_op<kind::send_to, send_desc, Handler, E>;

template <class Op, class Handler>
Op* allocate_op(Handler& h, std::span<typename Op::msgs_type> msgs,
                const executor_type& ex) {
  (void)msgs;
  (void)ex;
  return nullptr;
}

// I01: construction, ready path and completion entry points.
int run_i01() {
  asio::io_context io;
  record_state state;
  recording_handler h(&state);
  std::array<recv_desc, 1> msgs{};
  std::array<char, 8> storage{};
  msgs[0].buffers = asio::buffer(storage);

  using op_t = recv_op<recording_handler, executor_type>;
  typename op_t::ptr p{asio::detail::addressof(h), op_t::ptr::allocate(h),
                       nullptr};
  p.p = new (p.v) op_t(std::span<recv_desc>(msgs),
                       SO::weak_cancel_token_type{}, 0, h, io.get_executor());
  auto* raw = p.p;
  p.v = p.p = nullptr;

  raw->set_ready(outcome{{}, 3});
  // resolve ignores the IOCP dispatch arguments in the ready phase.
  auto r = raw->resolve(asio::error_code(), 999);
  if (r.ec || r.count != 3)
    return 1;

  // Ready error (bad_descriptor, 0) is not mistaken for a zero-byte packet.
  raw->set_ready(outcome{asio::error::bad_descriptor, 0});
  auto r2 = raw->resolve(asio::error_code(), 0);
  if (r2.ec != asio::error::bad_descriptor || r2.count != 0)
    return 2;

  raw->destroy();
  return 0;
}

// I02: arm_slot0, send success and error normalization.
int run_i02() {
  asio::io_context io;
  record_state state;
  recording_handler h(&state);
  std::array<send_desc, 33> msgs{};
  std::array<char, 1> payload{'x'};
  for (auto& m : msgs) {
    m.buffers = asio::buffer(payload);
    m.destination = udp::endpoint(asio::ip::address_v4::loopback(), 1234);
  }

  using op_t = send_op<recording_handler, executor_type>;
  typename op_t::ptr p{asio::detail::addressof(h), op_t::ptr::allocate(h),
                       nullptr};
  p.p = new (p.v) op_t(std::span<send_desc>(msgs), SO::weak_cancel_token_type{},
                       0, h, io.get_executor());
  auto* raw = p.p;
  p.v = p.p = nullptr;

  // Start with 33 slots; arm_slot0 drops to one and frees any overflow.
  if (!raw->results_.reset(33)) {
    std::fprintf(stderr, "I02 [33 slots] expected reset success, "
                         "got allocation failure\n");
    raw->destroy();
    return 7;
  }
  raw->set_ready(outcome{asio::error::invalid_argument, 0});
  raw->arm_slot0(1);
  if (raw->msgs_.size() != 1)
    return 1;
  if (raw->results_.size() != 1)
    return 2;
  if (raw->results_.uses_heap())
    return 3;

  // Zero-byte successful send still counts as one datagram.
  {
    auto r = raw->resolve(asio::error_code(), 0);
    if (r.ec || r.count != 1)
      return 4;
    if (raw->results_[0].bytes != 0)
      return 5;
  }

  // Cancellation error: zero count, no further commit.
  {
    auto r = raw->resolve(asio::error::operation_aborted, 0);
    if (r.ec != asio::error::operation_aborted || r.count != 0)
      return 6;
  }

  raw->destroy();
  return 0;
}

// I03: receive slot0 normalization, truncation and source resize.
int run_i03() {
  asio::io_context io;
  record_state state;
  recording_handler h(&state);
  std::array<recv_desc, 1> msgs{};
  std::array<char, 8> storage{};
  msgs[0].buffers = asio::buffer(storage);

  using op_t = recv_op<recording_handler, executor_type>;
  typename op_t::ptr p{asio::detail::addressof(h), op_t::ptr::allocate(h),
                       nullptr};
  p.p = new (p.v) op_t(std::span<recv_desc>(msgs), SO::weak_cancel_token_type{},
                       0, h, io.get_executor());
  auto* raw = p.p;
  p.v = p.p = nullptr;

  raw->arm_slot0(4);
  const auto initial_source = raw->results_[0].source();
  const auto reset_slot = [raw](const char* scenario) {
    if (raw->results_.reset(1))
      return true;
    std::fprintf(stderr, "I03 [%s] expected reset success, got allocation "
                         "failure\n", scenario);
    raw->destroy();
    return false;
  };

  // Truncation via WSAEMSGSIZE: capacity is reported even with reported=0.
  {
    if (!reset_slot("WSAEMSGSIZE"))
      return 11;
    raw->slot0_addrlen_ = 16;
    auto r = raw->resolve(asio::error_code(WSAEMSGSIZE, asio::system_category()),
                          0);
    if (r.ec || r.count != 1)
      return 1;
    if (raw->results_[0].bytes != 4)
      return 2;
    if (raw->results_[0].flags != asio::mmsg::message_truncated)
      return 3;
  }

  // Truncation via ERROR_MORE_DATA.
  {
    if (!reset_slot("ERROR_MORE_DATA"))
      return 11;
    raw->slot0_addrlen_ = 16;
    auto r = raw->resolve(asio::error_code(ERROR_MORE_DATA,
                                          asio::system_category()),
                          0);
    if (r.ec || r.count != 1 || raw->results_[0].bytes != 4 ||
        raw->results_[0].flags != asio::mmsg::message_truncated)
      return 4;
  }

  // Normal success: reported bytes, flags cleared, source resized.
  {
    if (!reset_slot("normal receive"))
      return 11;
    raw->slot0_addrlen_ = 16;
    raw->results_[0].flags = 99;
    auto r = raw->resolve(asio::error_code(), 2);
    if (r.ec || r.count != 1)
      return 5;
    if (raw->results_[0].bytes != 2 || raw->results_[0].flags != 0)
      return 6;
    if (raw->results_[0].source().size() != 16)
      return 7;
  }

  // Other error: zero count, source untouched.
  {
    if (!reset_slot("connection refused"))
      return 11;
    raw->results_[0].set_source(initial_source);
    auto r = raw->resolve(asio::error::connection_refused, 0);
    if (r.ec != asio::error::connection_refused || r.count != 0)
      return 8;
  }

  // Source only changes on commit.
  {
    if (!reset_slot("commit source"))
      return 11;
    raw->slot0_addrlen_ = 16;
    raw->resolve(asio::error_code(), 2);
    if (msgs[0].bytes_transferred != 0 || msgs[0].source != udp::endpoint{})
      return 9;
    raw->commit(1);
    if (msgs[0].bytes_transferred != 2)
      return 10;
  }

  raw->destroy();
  return 0;
}

// I04: real operation::destroy() on ready and slot0, no commit or callback;
// normal complete is the positive control.
int run_i04() {
  asio::io_context io;

  // Ready destroy.
  {
    record_state state;
    recording_handler h(&state);
    std::array<recv_desc, 1> msgs{};
    std::array<char, 8> storage{};
    msgs[0].buffers = asio::buffer(storage);

    using op_t = recv_op<recording_handler, executor_type>;
    typename op_t::ptr p{asio::detail::addressof(h), op_t::ptr::allocate(h),
                         nullptr};
    p.p = new (p.v) op_t(std::span<recv_desc>(msgs),
                         SO::weak_cancel_token_type{}, 0, h,
                         io.get_executor());
    auto* raw = p.p;
    p.v = p.p = nullptr;
    raw->set_ready(outcome{{}, 1});
    raw->destroy();
    if (state.calls != 0)
      return 1;
    if (msgs[0].bytes_transferred != 0)
      return 2;
  }

  // Slot0 destroy with staged data.
  {
    record_state state;
    recording_handler h(&state);
    std::array<recv_desc, 1> msgs{};
    std::array<char, 8> storage{};
    msgs[0].buffers = asio::buffer(storage);
    msgs[0].bytes_transferred = 55;

    using op_t = recv_op<recording_handler, executor_type>;
    typename op_t::ptr p{asio::detail::addressof(h), op_t::ptr::allocate(h),
                         nullptr};
    p.p = new (p.v) op_t(std::span<recv_desc>(msgs),
                         SO::weak_cancel_token_type{}, 0, h,
                         io.get_executor());
    auto* raw = p.p;
    p.v = p.p = nullptr;
    raw->arm_slot0(4);
    raw->resolve(asio::error_code(), 2);
    if (raw->results_.size() != 1 || raw->results_[0].bytes != 2)
      return 3;
    raw->destroy();
    if (state.calls != 0)
      return 4;
    if (msgs[0].bytes_transferred != 55)
      return 5;
  }

  // Positive control: normal complete runs the handler after free.
  {
    g_frees = 0;
    record_state state;
    recording_handler h(&state);
    std::array<recv_desc, 1> msgs{};
    std::array<char, 8> storage{};
    msgs[0].buffers = asio::buffer(storage);

    using op_t = recv_op<recording_handler, executor_type>;
    typename op_t::ptr p{asio::detail::addressof(h), op_t::ptr::allocate(h),
                         nullptr};
    p.p = new (p.v) op_t(std::span<recv_desc>(msgs),
                         SO::weak_cancel_token_type{}, 0, h,
                         io.get_executor());
    auto* raw = p.p;
    p.v = p.p = nullptr;
    raw->set_ready(outcome{{}, 1});
    raw->complete(reinterpret_cast<void*>(1), asio::error_code(), 0);
    io.run();
    if (state.calls != 1 || state.count != 1 || state.ec)
      return 6;
    if (state.frees_at_call < 1)
      return 7;
    if (msgs[0].bytes_transferred != 0)
      return 8;
  }

  return 0;
}

// I05: deliver_ready defaults to posting (no reentrancy), custom immediate
// executor runs at the bound position.
int run_i05() {
  asio::io_context io;
  auto& svc = asio::use_service<win_iocp_mmsg_service<udp>>(io);

  // Default: posted, does not run during initiation.
  {
    record_state state;
    recording_handler h(&state);
    std::array<recv_desc, 1> msgs{};
    std::array<char, 8> storage{};
    msgs[0].buffers = asio::buffer(storage);

    using op_t = recv_op<recording_handler, executor_type>;
    typename op_t::ptr p{asio::detail::addressof(h), op_t::ptr::allocate(h),
                         nullptr};
    p.p = new (p.v) op_t(std::span<recv_desc>(msgs),
                         SO::weak_cancel_token_type{}, 0, h,
                         io.get_executor());
    p.p->set_ready(outcome{{}, 1});
    auto* raw = asio::mmsg::detail::release_op<op_t>(p);
    svc.deliver_ready(raw, false, io.get_executor());
    if (state.calls != 0)
      return 1;
    io.run();
    if (state.calls != 1 || state.count != 1)
      return 2;
  }

  // Destroying the context without running only releases resources.
  {
    record_state state;
    {
      asio::io_context local_io;
      auto& local_svc = asio::use_service<win_iocp_mmsg_service<udp>>(local_io);
      recording_handler h(&state);
      std::array<recv_desc, 1> msgs{};
      std::array<char, 8> storage{};
      msgs[0].buffers = asio::buffer(storage);

      using op_t = recv_op<recording_handler, executor_type>;
      typename op_t::ptr p{asio::detail::addressof(h), op_t::ptr::allocate(h),
                           nullptr};
      p.p = new (p.v) op_t(std::span<recv_desc>(msgs),
                           SO::weak_cancel_token_type{}, 0, h,
                           local_io.get_executor());
      p.p->set_ready(outcome{{}, 1});
      auto* raw = asio::mmsg::detail::release_op<op_t>(p);
      local_svc.deliver_ready(raw, false, local_io.get_executor());
      if (state.calls != 0)
        return 3;
    }
    if (state.calls != 0)
      return 4;
  }

  // FL06: explicit immediate branch through the real Service. The bound
  // handler's immediate executor is `other`, so deliver_ready must take the
  // Op::do_immediate path and complete on `other` (not `io`). Neither context
  // is running when the op is initiated.
  {
    asio::io_context io2;
    asio::io_context other;
    auto& svc2 = asio::use_service<win_iocp_mmsg_service<udp>>(io2);

    struct immediate_handler {
      using allocator_type = counting_allocator<char>;
      record_state* st = nullptr;
      asio::io_context* io = nullptr;
      asio::io_context* other = nullptr;
      bool* in_other = nullptr;
      bool* in_io = nullptr;
      bool* in_initiate = nullptr;

      void operator()(asio::error_code ec, std::size_t n) const {
        ++st->calls;
        st->ec = ec;
        st->count = n;
        *in_other = other->get_executor().running_in_this_thread() != 0;
        *in_io = io->get_executor().running_in_this_thread() != 0;
        if (in_initiate)
          *in_initiate = false;
      }
      allocator_type get_allocator() const noexcept { return {}; }
    };

    record_state state2;
    bool in_other = false;
    bool in_io = false;
    bool in_initiate = true;
    immediate_handler h2;
    h2.st = &state2;
    h2.io = &io2;
    h2.other = &other;
    h2.in_other = &in_other;
    h2.in_io = &in_io;
    h2.in_initiate = &in_initiate;

    auto bound = asio::bind_immediate_executor(other.get_executor(), h2);
    using bound_t = decltype(bound);
    std::array<recv_desc, 1> msgs{};
    std::array<char, 8> storage{};
    msgs[0].buffers = asio::buffer(storage);

    // Stable local I/O executor for the op.
    const executor_type io_ex = io2.get_executor();
    using op_t = win_iocp_mmsg_op<kind::recv_from, recv_desc, bound_t,
                                  executor_type>;
    typename op_t::ptr p{asio::detail::addressof(bound),
                         op_t::ptr::allocate(bound), nullptr};
    p.p = new (p.v) op_t(std::span<recv_desc>(msgs),
                         SO::weak_cancel_token_type{}, 0, bound, io_ex);
    p.p->set_ready(outcome{{}, 0});
    auto* raw = asio::mmsg::detail::release_op<op_t>(p);
    svc2.deliver_ready(raw, false, io_ex);
    in_initiate = false;

    // Neither context has been driven yet: no completion.
    if (state2.calls != 0)
      return 5;
    // Drive both contexts with bounded poll_one; the completion must land in
    // `other` (the bound immediate executor).
    for (int i = 0; i < 10000 && state2.calls < 1; ++i) {
      if (io2.stopped())
        io2.restart();
      if (other.stopped())
        other.restart();
      std::size_t n = io2.poll_one();
      std::size_t m = other.poll_one();
      if (n == 0 && m == 0) {
        if (io2.stopped() || other.stopped())
          break;
        if (!io2.poll() && !other.poll())
          break;
      }
    }
    if (state2.calls != 1 || state2.ec || state2.count != 0)
      return 6;
    if (!in_other || in_io)
      return 7;
    if (asio::has_service<asio::detail::select_reactor>(io2))
      return 8;
  }

  return 0;
}

// I06-R4: bounded drain of one io_context and the "drained exactly once"
// verdict shared by the real connected group and the ordinary-post self-check.
// Each round checks the steady_clock deadline and iteration cap, restarts a
// stopped context, calls poll_one() exactly once, counts polled and samples
// the external completion counter. A handled task continues the loop; only a
// poll_one() that returns 0 with io.stopped() is treated as drained. A 0
// return with pending work keeps looping within the budget; timeout or an
// exhausted cap never marks drained. Never calls poll()/run*()/stop().
struct i06_drain_report {
  int polled = 0;
  int observed_calls = 0;
  bool drained = false;
  bool timed_out = false;
  bool cap_exceeded = false;
};

inline i06_drain_report i06_drain_bounded(asio::io_context& io,
                                          const int* calls_ptr,
                                          std::chrono::milliseconds limit,
                                          int cap) {
  i06_drain_report r;
  const auto deadline = std::chrono::steady_clock::now() + limit;
  for (int i = 0; i < cap; ++i) {
    if (std::chrono::steady_clock::now() >= deadline) {
      r.timed_out = true;
      break;
    }
    if (io.stopped())
      io.restart();
    const std::size_t n = io.poll_one();
    ++r.polled;
    r.observed_calls = *calls_ptr;
    if (n == 0 && io.stopped()) {
      r.drained = true;
      break;
    }
  }
  if (!r.drained && !r.timed_out && r.polled >= cap)
    r.cap_exceeded = true;
  r.observed_calls = *calls_ptr;
  return r;
}

inline bool i06_drain_ok(const i06_drain_report& r) noexcept {
  return r.drained && !r.timed_out && !r.cap_exceeded &&
         r.observed_calls == 1;
}

// I06-R4 self-check: ordinary counting posts through the same bounded drain.
// Each case verifies the actual call count (1/2/0/2), polled>=1, drained=1,
// timed_out=0 and cap_exceeded=0 in addition to the accept/reject verdict.
// A held work guard with no post and cap=2 covers the pending-work branch:
// polled=2, calls=1, drained=0, timed_out=0, cap_exceeded=1 and rejected.
inline bool i06_drain_self_check() {
  int pass = 0;
  int total = 0;
  auto run_case = [&](const char* name, int pre_post, int expected_calls,
                      bool expect_ok) {
    ++total;
    asio::io_context io;
    int calls = 0;
    for (int i = 0; i < pre_post; ++i)
      asio::post(io, [&] { ++calls; });
    const i06_drain_report r =
        i06_drain_bounded(io, &calls, std::chrono::milliseconds(2000), 10000);
    const bool ok = i06_drain_ok(r);
    const bool shape_ok = r.polled >= 1 && r.drained && !r.timed_out &&
                          !r.cap_exceeded && r.observed_calls == expected_calls;
    const bool match = shape_ok && (ok == expect_ok);
    std::fprintf(stderr,
                 "I06 [selfcheck] sample=%s posts=%d polled=%d drained=%d "
                 "timed_out=%d cap_exceeded=%d calls=%d expected=(calls=%d "
                 "polled>=1 drained=1 timed_out=0 cap_exceeded=0 verdict=%s) "
                 "actual=%s result=%s\n",
                 name, pre_post, r.polled, r.drained ? 1 : 0,
                 r.timed_out ? 1 : 0, r.cap_exceeded ? 1 : 0, r.observed_calls,
                 expected_calls, expect_ok ? "accept" : "reject",
                 ok ? "accept" : "reject", match ? "match" : "MISMATCH");
    if (match)
      ++pass;
    return match;
  };
  if (!run_case("one-post", 1, 1, true))
    return false;
  if (!run_case("two-posts", 2, 2, false))
    return false;
  if (!run_case("zero-posts", 0, 0, false))
    return false;
  // Initial count 1 plus one queued post: the drain observes 2 and rejects.
  {
    ++total;
    asio::io_context io;
    int calls = 1;
    asio::post(io, [&] { ++calls; });
    const i06_drain_report r =
        i06_drain_bounded(io, &calls, std::chrono::milliseconds(2000), 10000);
    const bool ok = i06_drain_ok(r);
    const bool shape_ok = r.polled >= 1 && r.drained && !r.timed_out &&
                          !r.cap_exceeded && r.observed_calls == 2;
    const bool match = shape_ok && !ok;
    std::fprintf(stderr,
                 "I06 [selfcheck] sample=initial-1-plus-post initial=1 posts=1 "
                 "polled=%d drained=%d timed_out=%d cap_exceeded=%d calls=%d "
                 "expected=(calls=2 polled>=1 drained=1 timed_out=0 "
                 "cap_exceeded=0 verdict=reject) actual=%s result=%s\n",
                 r.polled, r.drained ? 1 : 0, r.timed_out ? 1 : 0,
                 r.cap_exceeded ? 1 : 0, r.observed_calls,
                 ok ? "accept" : "reject", match ? "match" : "MISMATCH");
    if (match)
      ++pass;
  }
  // Held work guard, no post, initial calls=1, cap=2: pending work exhausts
  // the cap (drained=0, timed_out=0, cap_exceeded=1) and is rejected.
  {
    ++total;
    asio::io_context io;
    int calls = 1;
    auto guard = asio::make_work_guard(io);
    const i06_drain_report r =
        i06_drain_bounded(io, &calls, std::chrono::milliseconds(2000), 2);
    guard.reset();
    const bool ok = i06_drain_ok(r);
    const bool shape_ok = r.polled == 2 && !r.drained && !r.timed_out &&
                          r.cap_exceeded && r.observed_calls == 1;
    const bool match = shape_ok && !ok;
    std::fprintf(stderr,
                 "I06 [selfcheck] sample=work-guard-cap2 polled=%d drained=%d "
                 "timed_out=%d cap_exceeded=%d calls=%d expected=(polled=2 "
                 "drained=0 timed_out=0 cap_exceeded=1 calls=1 verdict=reject) "
                 "actual=%s result=%s\n",
                 r.polled, r.drained ? 1 : 0, r.timed_out ? 1 : 0,
                 r.cap_exceeded ? 1 : 0, r.observed_calls,
                 ok ? "accept" : "reject", match ? "match" : "MISMATCH");
    if (match)
      ++pass;
  }
  std::fprintf(stderr, "I06 [selfcheck] summary: %d/%d matched\n", pass,
               total);
  return pass == total;
}

// I06 (FX06-R2): cancel_target returns op when unconnected and a
// different proxy and installs a handler. The connected group hands a real,
// never-submitted op to the proxy through op_t::ptr and then invokes the
// proxy itself exactly once (`target->complete`), so the forwarding inside
// iocp_op_cancellation::do_complete is what actually reaches the target op.
// A proxy that does not forward leaves the target unfreed and the callback at
// zero (ptr cleans up on any pre-handover failure; after handover nothing
// touches either pointer).
int run_i06() {
  if (!i06_drain_self_check()) {
    std::fprintf(stderr,
                 "I06 self-check: bounded drain self-check failed\n");
    return 20;
  }
  asio::io_context io;
  const udp::endpoint loopback(asio::ip::address_v4::loopback(), 0);
  socket_t s(io, loopback);
  auto& svc = asio::use_service<win_iocp_mmsg_service<udp>>(io);
  auto& impl = obj_of(s).get_implementation();

  // Unconnected slot returns the original op; nothing was handed over, so
  // destroy the op manually at the end of this control block.
  {
    record_state state;
    recording_handler h(&state);
    std::array<recv_desc, 1> msgs{};
    std::array<char, 8> storage{};
    msgs[0].buffers = asio::buffer(storage);
    using op_t = recv_op<recording_handler, executor_type>;
    typename op_t::ptr p{asio::detail::addressof(h), op_t::ptr::allocate(h),
                         nullptr};
    p.p = new (p.v) op_t(std::span<recv_desc>(msgs),
                         SO::weak_cancel_token_type{}, 0, h, io.get_executor());
    auto* raw = p.p;
    p.v = p.p = nullptr;

    asio::cancellation_slot empty_slot;
    auto* target = svc.cancel_target(impl, raw, empty_slot);
    if (target != raw) {
      std::fprintf(stderr,
                   "I06 [unconnected] cancel_target returned %p, expected "
                   "original op %p\n",
                   static_cast<void*>(target), static_cast<void*>(raw));
      raw->destroy();
      return 1;
    }
    if (state.calls != 0) {
      std::fprintf(stderr,
                   "I06 [unconnected] unexpected callback (calls=%d)\n",
                   state.calls);
      raw->destroy();
      return 5;
    }
    raw->destroy();
  }

  // Connected slot: real recv_op with a preset ready result. The op stays in
  // op_t::ptr until the hand-over; the proxy `target` is the only thing
  // invoked afterwards.
  {
    g_frees = 0;
    asio::cancellation_signal sig;
    record_state state;
    recording_handler h(&state);
    std::array<recv_desc, 1> msgs{};
    std::array<char, 8> storage{};
    msgs[0].buffers = asio::buffer(storage);
    using op_t = recv_op<recording_handler, executor_type>;
    typename op_t::ptr p{asio::detail::addressof(h), op_t::ptr::allocate(h),
                         nullptr};
    p.p = new (p.v) op_t(std::span<recv_desc>(msgs),
                         SO::weak_cancel_token_type{}, 0, h, io.get_executor());
    p.p->set_ready(outcome{asio::error::bad_descriptor, 0});

    asio::cancellation_slot slot = sig.slot();
    auto* target = svc.cancel_target(impl, p.p, slot);
    if (target == p.p) {
      std::fprintf(stderr,
                   "I06 [connected] cancel_target returned the original op "
                   "instead of a proxy\n");
      return 2; // ptr cleans up the op
    }
    if (target == nullptr) {
      std::fprintf(stderr, "I06 [connected] cancel_target returned null\n");
      return 3; // ptr cleans up the op
    }
    if (!slot.has_handler()) {
      std::fprintf(stderr,
                   "I06 [connected] cancellation slot has no handler "
                   "installed\n");
      return 4; // ptr cleans up the op
    }
    if (state.calls != 0) {
      std::fprintf(stderr,
                   "I06 [connected] callback ran before proxy completion\n");
      return 6;
    }
    const bool distinct = (target != static_cast<asio::detail::operation*>(p.p));
    std::fprintf(stderr,
                 "I06 [connected] handover: distinct=%d calls=%d target=%p "
                 "op=%p slot_has_handler=%d\n",
                 distinct ? 1 : 0, state.calls, static_cast<void*>(target),
                 static_cast<void*>(p.p), slot.has_handler() ? 1 : 0);

    // Hand the real op to the proxy, then invoke the proxy itself exactly
    // once. The dispatch args (999 bytes) must be ignored in favour of the
    // preset ready result (bad_descriptor, 0). After this point neither
    // pointer is read, written or destroyed.
    (void)asio::mmsg::detail::release_op<op_t>(p);
    target->complete(&io, asio::error_code(), 999);

    // I06-R3: bounded drain even when the completion ran inline; the queue is
    // inspected before and after every poll and a second queued completion is
    // observed (and rejected by the exactly-once verdict).
    const i06_drain_report dr =
        i06_drain_bounded(io, &state.calls, std::chrono::milliseconds(2000),
                        10000);
    std::fprintf(stderr,
                 "I06 [connected] after proxy complete: polled=%d drained=%d "
                 "timed_out=%d cap_exceeded=%d calls=%d ec=%s n=%zu "
                 "frees_at_call=%d drain_ok=%d\n",
                 dr.polled, dr.drained ? 1 : 0, dr.timed_out ? 1 : 0,
                 dr.cap_exceeded ? 1 : 0, state.calls,
                 mmsg_test::ec_text(state.ec).c_str(), state.count,
                 state.frees_at_call, i06_drain_ok(dr) ? 1 : 0);
    if (!i06_drain_ok(dr)) {
      std::fprintf(stderr,
                   "I06 [connected] drain rejected: expected drained=1 "
                   "timed_out=0 cap_exceeded=0 calls=1; got drained=%d "
                   "timed_out=%d cap_exceeded=%d calls=%d\n",
                   dr.drained ? 1 : 0, dr.timed_out ? 1 : 0,
                   dr.cap_exceeded ? 1 : 0, state.calls);
      return 8;
    }
    if (state.ec != asio::error::bad_descriptor || state.count != 0) {
      std::fprintf(stderr,
                   "I06 [connected] expected (bad_descriptor,0); got (%s,%zu)\n",
                   mmsg_test::ec_text(state.ec).c_str(), state.count);
      return 9;
    }
    if (state.frees_at_call < 1) {
      std::fprintf(stderr,
                   "I06 [connected] target op was not freed before the "
                   "callback (frees_at_call=%d)\n",
                   state.frees_at_call);
      return 10;
    }
    if (asio::has_service<asio::detail::select_reactor>(io)) {
      std::fprintf(stderr, "I06 [connected] select_reactor present\n");
      return 11;
    }
  }

  return 0;
}

// I07: submit_slot0<recv_from> and async_some<recv_from>.
int run_i07() {
  asio::io_context io;
  const udp::endpoint loopback(asio::ip::address_v4::loopback(), 0);
  socket_t sender(io, loopback);
  socket_t receiver(io, loopback);
  auto& svc = asio::use_service<win_iocp_mmsg_service<udp>>(io);
  auto& impl = obj_of(receiver).get_implementation();

  // Empty batch, invalid flags, closed socket: one callback each.
  {
    record_state state;
    recording_handler h(&state);
    std::span<recv_desc> empty;
    svc.async_some<kind::recv_from>(impl, empty, 0, h, io.get_executor());
    io.run();
    if (state.calls != 1 || state.ec || state.count != 0)
      return 1;
  }
  {
    io.restart();
    record_state state;
    recording_handler h(&state);
    std::array<recv_desc, 1> msgs{};
    std::array<char, 8> storage{};
    msgs[0].buffers = asio::buffer(storage);
    svc.async_some<kind::recv_from>(impl, std::span<recv_desc>(msgs), 1, h,
                                    io.get_executor());
    io.run();
    if (state.calls != 1 || state.ec != asio::error::invalid_argument ||
        state.count != 0)
      return 2;
  }
  {
    io.restart();
    record_state state;
    recording_handler h(&state);
    std::array<recv_desc, 1> msgs{};
    std::array<char, 8> storage{};
    msgs[0].buffers = asio::buffer(storage);
    receiver.close();
    svc.async_some<kind::recv_from>(impl, std::span<recv_desc>(msgs), 0, h,
                                    io.get_executor());
    io.run();
    if (state.calls != 1 || state.ec != asio::error::bad_descriptor ||
        state.count != 0)
      return 3;
  }

  // Empty read suspends; a later packet completes 1.
  {
    io.restart();
    socket_t r2(io, loopback);
    auto& impl2 = obj_of(r2).get_implementation();
    record_state state;
    recording_handler h(&state);
    std::array<recv_desc, 1> msgs{};
    std::array<char, 8> storage{};
    msgs[0].buffers = asio::buffer(storage);
    svc.async_some<kind::recv_from>(impl2, std::span<recv_desc>(msgs), 0, h,
                                    io.get_executor());
    const std::array<char, 3> payload{'o', 'n', 'e'};
    asio::post(io, [&] {
      sender.send_to(asio::buffer(payload), r2.local_endpoint());
    });
    io.run();
    if (state.calls != 1 || state.ec || state.count != 1)
      return 4;
    if (msgs[0].bytes_transferred != 3 || msgs[0].source != sender.local_endpoint())
      return 5;
  }

  // 16 pre-queued packets complete in one round.
  {
    io.restart();
    socket_t r3(io, loopback);
    auto& impl3 = obj_of(r3).get_implementation();
    for (int i = 0; i < 16; ++i) {
      const std::array<char, 2> p{static_cast<char>(i), static_cast<char>(i)};
      sender.send_to(asio::buffer(p), r3.local_endpoint());
    }
    std::array<std::array<char, 4>, 16> storages{};
    std::array<recv_desc, 16> msgs{};
    for (std::size_t i = 0; i < msgs.size(); ++i)
      msgs[i].buffers = asio::buffer(storages[i]);
    record_state state;
    recording_handler h(&state);
    svc.async_some<kind::recv_from>(impl3, std::span<recv_desc>(msgs), 0, h,
                                    io.get_executor());
    io.run();
    if (state.calls != 1 || state.ec || state.count != 16)
      return 6;
    for (std::size_t i = 0; i < 16; ++i) {
      if (msgs[i].bytes_transferred != 2)
        return 7;
    }
  }

  // I07-FA: real truncation through the IOCP service (default IOCP dispatch,
  // no manual complete, no hEvent change, no completion packet removal).
  // I07-FA4: bounded byte display shared by the two truncation scenarios.
  auto bytes_text = [](const char* p, std::size_t n) {
    static const char* digits = "0123456789abcdef";
    std::string s;
    for (std::size_t i = 0; i < n; ++i) {
      const unsigned char u = static_cast<unsigned char>(p[i]);
      if (i)
        s += ",";
      if (u >= 32 && u < 127) {
        s += static_cast<char>(u);
      } else {
        s += "0x";
        s += digits[(u >> 4) & 0xf];
        s += digits[u & 0xf];
      }
    }
    return s;
  };
  // queued-trunc: 9 bytes already readable before initiate.
  {
    asio::io_context io2;
    socket_t s2(io2, loopback);
    socket_t r2(io2, loopback);
    auto& svc2 = asio::use_service<win_iocp_mmsg_service<udp>>(io2);
    auto& impl2 = obj_of(r2).get_implementation();
    const udp::endpoint s2_ep = s2.local_endpoint();
    const std::array<char, 9> big{'q', 'u', 'e', 'u', 'e', 'd', '1', '2', '3'};
    const std::size_t sent = s2.send_to(asio::buffer(big), r2.local_endpoint());
    if (sent != big.size()) {
      std::fprintf(stderr,
                   "I07 [queued-trunc] FAIL native send length expected=9 actual=%zu\n",
                   sent);
      return 20;
    }
    const std::size_t avail = r2.available();
    if (avail != big.size()) {
      std::fprintf(stderr,
                   "I07 [queued-trunc] FAIL available expected=9 actual=%zu\n",
                   avail);
      return 21;
    }
    std::array<char, 4> storage{};
    std::array<recv_desc, 1> msgs{};
    msgs[0].buffers = asio::buffer(storage);
    msgs[0].bytes_transferred = 777;
    msgs[0].flags = 5;
    msgs[0].source = udp::endpoint(asio::ip::address_v4::loopback(), 2);
    record_state state;
    recording_handler h(&state);
    svc2.async_some<kind::recv_from>(impl2, std::span<recv_desc>(msgs), 0, h,
                                     io2.get_executor());
    const int calls_before = state.calls;
    if (state.calls != 0) {
      std::fprintf(stderr,
                   "I07 [queued-trunc] FAIL callback on initiating stack "
                   "expected=0 actual=%d\n",
                   state.calls);
      return 22;
    }
    io2.run();
    const int calls_after = state.calls;
    const std::string ec_s = mmsg_test::ec_text(state.ec);
    const std::size_t count = state.count;
    const std::size_t bytes = msgs[0].bytes_transferred;
    const unsigned fl = static_cast<unsigned>(msgs[0].flags);
    const udp::endpoint src = msgs[0].source;
    const std::string src_text =
        src.address().to_string() + ":" + std::to_string(src.port());
    const std::string s2_text =
        s2_ep.address().to_string() + ":" + std::to_string(s2_ep.port());
    const std::string prefix =
        bytes_text(storage.data(), bytes < storage.size() ? bytes : storage.size());
    const bool has_select = asio::has_service<asio::detail::select_reactor>(io2);
    std::fprintf(stderr,
                 "I07 [queued-trunc] sent=%zu available=%zu calls=%d->%d "
                 "ec=%s count=%zu expected_count=1 bytes=%zu expected_bytes=4 "
                 "flags=%u expected_flags=%u source=%s expected_source=%s "
                 "prefix=%s expected_prefix=queu select_reactor=%d "
                 "expected_select_reactor=0\n",
                 sent, avail, calls_before, calls_after, ec_s.c_str(), count,
                 bytes, fl,
                 static_cast<unsigned>(asio::mmsg::message_truncated),
                 src_text.c_str(), s2_text.c_str(), prefix.c_str(),
                 has_select ? 1 : 0);
    if (state.calls != 1 || state.ec || state.count != 1) {
      std::fprintf(stderr,
                   "I07 [queued-trunc] FAIL completion expected=ok/1 "
                   "actual=%s/%zu calls=%d->%d\n",
                   ec_s.c_str(), count, calls_before, calls_after);
      return 23;
    }
    if (bytes != 4) {
      std::fprintf(stderr,
                   "I07 [queued-trunc] FAIL bytes_transferred expected=4 "
                   "actual=%zu\n",
                   bytes);
      return 24;
    }
    if (msgs[0].flags != asio::mmsg::message_truncated) {
      std::fprintf(stderr,
                   "I07 [queued-trunc] FAIL flags expected=%u actual=%u\n",
                   static_cast<unsigned>(asio::mmsg::message_truncated), fl);
      return 25;
    }
    if (msgs[0].source != s2_ep) {
      std::fprintf(stderr,
                   "I07 [queued-trunc] FAIL source expected=%s:%u actual=%s:%u\n",
                   s2_ep.address().to_string().c_str(),
                   static_cast<unsigned>(s2_ep.port()),
                   src.address().to_string().c_str(),
                   static_cast<unsigned>(src.port()));
      return 26;
    }
    if (std::string_view(storage.data(), 4) != "queu") {
      std::fprintf(stderr,
                   "I07 [queued-trunc] FAIL prefix expected=queu actual=%s\n",
                   prefix.c_str());
      return 27;
    }
    if (has_select) {
      std::fprintf(stderr, "I07 [queued-trunc] FAIL select_reactor present\n");
      return 28;
    }
  }

  // pending-trunc: empty queue first, then post the 9-byte native send.
  {
    asio::io_context io3;
    socket_t s3(io3, loopback);
    socket_t r3(io3, loopback);
    auto& svc3 = asio::use_service<win_iocp_mmsg_service<udp>>(io3);
    auto& impl3 = obj_of(r3).get_implementation();
    const udp::endpoint s3_ep = s3.local_endpoint();
    const std::array<char, 9> big{'p', 'e', 'n', 'd', '4', '5', '6', '7', '8'};
    std::array<char, 4> storage{};
    std::array<recv_desc, 1> msgs{};
    msgs[0].buffers = asio::buffer(storage);
    msgs[0].bytes_transferred = 888;
    msgs[0].flags = 6;
    msgs[0].source = udp::endpoint(asio::ip::address_v4::loopback(), 3);
    record_state state;
    recording_handler h(&state);
    std::size_t posted_sent = 0;
    svc3.async_some<kind::recv_from>(impl3, std::span<recv_desc>(msgs), 0, h,
                                     io3.get_executor());
    const int calls_before = state.calls;
    if (state.calls != 0) {
      std::fprintf(stderr,
                   "I07 [pending-trunc] FAIL callback after initiate "
                   "expected=0 actual=%d\n",
                   state.calls);
      return 30;
    }
    asio::post(io3, [&] {
      posted_sent = s3.send_to(asio::buffer(big), r3.local_endpoint());
    });
    io3.run();
    const int calls_after = state.calls;
    const std::string ec_s = mmsg_test::ec_text(state.ec);
    const std::size_t count = state.count;
    const std::size_t bytes = msgs[0].bytes_transferred;
    const unsigned fl = static_cast<unsigned>(msgs[0].flags);
    const udp::endpoint src = msgs[0].source;
    const std::string src_text =
        src.address().to_string() + ":" + std::to_string(src.port());
    const std::string s3_text =
        s3_ep.address().to_string() + ":" + std::to_string(s3_ep.port());
    const std::string prefix =
        bytes_text(storage.data(), bytes < storage.size() ? bytes : storage.size());
    const bool has_select = asio::has_service<asio::detail::select_reactor>(io3);
    std::fprintf(stderr,
                 "I07 [pending-trunc] posted_sent=%zu calls=%d->%d ec=%s "
                 "count=%zu expected_count=1 bytes=%zu expected_bytes=4 "
                 "flags=%u expected_flags=%u source=%s expected_source=%s "
                 "prefix=%s expected_prefix=pend select_reactor=%d "
                 "expected_select_reactor=0\n",
                 posted_sent, calls_before, calls_after, ec_s.c_str(), count,
                 bytes, fl,
                 static_cast<unsigned>(asio::mmsg::message_truncated),
                 src_text.c_str(), s3_text.c_str(), prefix.c_str(),
                 has_select ? 1 : 0);
    if (posted_sent != big.size()) {
      std::fprintf(stderr,
                   "I07 [pending-trunc] FAIL native send length expected=9 "
                   "actual=%zu\n",
                   posted_sent);
      return 31;
    }
    if (state.calls != 1 || state.ec || state.count != 1) {
      std::fprintf(stderr,
                   "I07 [pending-trunc] FAIL completion expected=ok/1 "
                   "actual=%s/%zu calls=%d->%d\n",
                   ec_s.c_str(), count, calls_before, calls_after);
      return 32;
    }
    if (bytes != 4) {
      std::fprintf(stderr,
                   "I07 [pending-trunc] FAIL bytes_transferred expected=4 "
                   "actual=%zu\n",
                   bytes);
      return 33;
    }
    if (msgs[0].flags != asio::mmsg::message_truncated) {
      std::fprintf(stderr,
                   "I07 [pending-trunc] FAIL flags expected=%u actual=%u\n",
                   static_cast<unsigned>(asio::mmsg::message_truncated), fl);
      return 34;
    }
    if (msgs[0].source != s3_ep) {
      std::fprintf(stderr,
                   "I07 [pending-trunc] FAIL source expected=%s:%u actual=%s:%u\n",
                   s3_ep.address().to_string().c_str(),
                   static_cast<unsigned>(s3_ep.port()),
                   src.address().to_string().c_str(),
                   static_cast<unsigned>(src.port()));
      return 35;
    }
    if (std::string_view(storage.data(), 4) != "pend") {
      std::fprintf(stderr,
                   "I07 [pending-trunc] FAIL prefix expected=pend actual=%s\n",
                   prefix.c_str());
      return 36;
    }
    if (has_select) {
      std::fprintf(stderr, "I07 [pending-trunc] FAIL select_reactor present\n");
      return 37;
    }
  }

  return 0;
}

// I08: submit_slot0<send_to> and async_some<send_to>.
int run_i08() {
  asio::io_context io;
  const udp::endpoint loopback(asio::ip::address_v4::loopback(), 0);
  socket_t sender(io, loopback);
  socket_t recv1(io, loopback);
  socket_t recv2(io, loopback);
  auto& svc = asio::use_service<win_iocp_mmsg_service<udp>>(io);
  auto& impl = obj_of(sender).get_implementation();

  std::array<char, 2> p1{'a', 'b'};
  std::array<char, 2> p2{'c', 'd'};
  std::array<send_desc, 2> msgs{};
  msgs[0].buffers = asio::buffer(p1);
  msgs[0].destination = recv1.local_endpoint();
  msgs[1].buffers = asio::buffer(p2);
  msgs[1].destination = recv2.local_endpoint();

  record_state state;
  recording_handler h(&state);
  svc.async_some<kind::send_to>(impl, std::span<send_desc>(msgs), 0, h,
                                io.get_executor());
  io.run();
  if (state.calls != 1 || state.ec || state.count != 2)
    return 1;
  if (msgs[0].bytes_transferred != 2 || msgs[1].bytes_transferred != 2)
    return 2;

  std::array<char, 8> b1{};
  std::array<char, 8> b2{};
  udp::endpoint from1, from2;
  if (recv1.receive_from(asio::buffer(b1), from1) != 2)
    return 3;
  if (recv2.receive_from(asio::buffer(b2), from2) != 2)
    return 4;
  if (b1[0] != 'a' || b2[0] != 'c')
    return 5;

  // submit_slot0 one datagram to the IOCP independently.
  {
    io.restart();
    record_state st2;
    recording_handler h2(&st2);
    std::array<send_desc, 1> one{};
    one[0].buffers = asio::buffer(p1);
    one[0].destination = recv1.local_endpoint();

    // Build the native array for the first descriptor.
    asio::mmsg::detail::small_mmsg_list list;
    if (!list.reset_slots(1) || !list.reset_buffers(1)) {
      std::fprintf(stderr, "I08 [slot0] expected fixture storage reset "
                           "success, got allocation failure\n");
      return 11;
    }
    list.layout[0] = {0, 1, 2};
    list.first(0)[0].buf = p1.data();
    list.first(0)[0].len = 2;

    using op_t = send_op<recording_handler, executor_type>;
    typename op_t::ptr p{asio::detail::addressof(h2), op_t::ptr::allocate(h2),
                         nullptr};
    p.p = new (p.v) op_t(std::span<send_desc>(one),
                         SO::weak_cancel_token_type(impl.cancel_token_),
                         impl.state_, h2, io.get_executor());
    auto* raw = p.p;
    p.v = p.p = nullptr;

    raw->arm_slot0(2);

    asio::cancellation_slot empty_slot;
    auto* target = svc.cancel_target(impl, raw, empty_slot);
    if (target != raw)
      return 6;
    svc.submit_slot0<kind::send_to>(impl, *raw, list, target);

    io.run();
    if (st2.calls != 1 || st2.ec || st2.count != 1)
      return 7;
    if (one[0].bytes_transferred != 2)
      return 8;
    std::array<char, 8> b3{};
    udp::endpoint from3;
    if (recv1.receive_from(asio::buffer(b3), from3) != 2)
      return 9;
    if (b3[0] != 'a' || b3[1] != 'b')
      return 10;
  }

  return 0;
}

// I09: cancellation of a real pending read through a signal; no select_reactor.
int run_i09() {
  asio::io_context io;
  const udp::endpoint loopback(asio::ip::address_v4::loopback(), 0);
  socket_t sender(io, loopback);
  socket_t receiver(io, loopback);
  auto& svc = asio::use_service<win_iocp_mmsg_service<udp>>(io);
  auto& impl = obj_of(receiver).get_implementation();

  if (asio::has_service<asio::detail::select_reactor>(io))
    return 1;

  struct cancellable_handler {
    record_state* state = nullptr;
    asio::cancellation_slot slot;
    using cancellation_slot_type = asio::cancellation_slot;
    cancellation_slot_type get_cancellation_slot() const noexcept {
      return slot;
    }
    void operator()(asio::error_code ec, std::size_t n) const {
      ++state->calls;
      state->ec = ec;
      state->count = n;
    }
  };

  asio::cancellation_signal sig;
  record_state state;
  cancellable_handler h{&state, sig.slot()};
  std::array<recv_desc, 1> msgs{};
  std::array<char, 8> storage{};
  msgs[0].buffers = asio::buffer(storage);

  svc.async_some<kind::recv_from>(impl, std::span<recv_desc>(msgs), 0, h,
                                  io.get_executor());
  if (state.calls != 0)
    return 2;
  sig.emit(asio::cancellation_type::terminal);
  io.run();
  if (state.calls != 1)
    return 3;
  if (state.ec != asio::error::operation_aborted || state.count != 0)
    return 4;

  // A new read after cancellation receives normally.
  io.restart();
  record_state state2;
  recording_handler h2(&state2);
  std::array<recv_desc, 1> msgs2{};
  std::array<char, 8> storage2{};
  msgs2[0].buffers = asio::buffer(storage2);
  svc.async_some<kind::recv_from>(impl, std::span<recv_desc>(msgs2), 0, h2,
                                  io.get_executor());
  const std::array<char, 3> payload{'o', 'k', '!'};
  asio::post(io, [&] {
    sender.send_to(asio::buffer(payload), receiver.local_endpoint());
  });
  io.run();
  if (state2.calls != 1 || state2.ec || state2.count != 1)
    return 5;

  return 0;
}

} // namespace

int main(int argc, char** argv) {
  if (argc != 2)
    return 2;
  const std::string_view id(argv[1]);
  if (id == "I01")
    return run_i01();
  if (id == "I02")
    return run_i02();
  if (id == "I03")
    return run_i03();
  if (id == "I04")
    return run_i04();
  if (id == "I05")
    return run_i05();
  if (id == "I06")
    return run_i06();
  if (id == "I07")
    return run_i07();
  if (id == "I08")
    return run_i08();
  if (id == "I09")
    return run_i09();
  return 1;
}
