#include <mmsg/detail/reactive/reactive_mmsg_service.hpp>
#include <mmsg/detail/socket_service_bridge.hpp>
#include "support.hpp"
#include <asio/any_io_executor.hpp>
#include <asio/bind_allocator.hpp>
#include <asio/bind_immediate_executor.hpp>
#include <asio/buffer.hpp>
#include <asio/cancellation_signal.hpp>
#include <asio/io_context.hpp>
#include <asio/ip/udp.hpp>
#include <asio/post.hpp>
#include <array>
#include <atomic>
#include <cstddef>
#include <cstdio>
#include <memory>
#include <string_view>
#include <type_traits>
#include <utility>
#include <vector>

#if !defined(ASIO_MMSG_BACKEND_REACTIVE)
# error "reactive_ops.cpp is Linux/Android epoll only"
#endif

namespace {

using asio::ip::udp;
using asio::mmsg::detail::batch_result;
using asio::mmsg::detail::kind;
using asio::mmsg::detail::reactive_mmsg_op;
using asio::mmsg::detail::reactive_mmsg_op_base;
using asio::mmsg::detail::reactive_mmsg_service;
using asio::mmsg::detail::small_mmsg_list;
using asio::mmsg::detail::socket_probe;
using socket_t = asio::basic_datagram_socket<udp, asio::any_io_executor>;

template <class S>
auto& obj_of(S& s) {
  return socket_probe<udp, asio::any_io_executor>::object(s);
}

static inline std::atomic<int> g_op_alive{0};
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
  std::size_t count = 0;
  asio::error_code ec{};
  int op_alive_at_call = -1;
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
    state->op_alive_at_call = g_op_alive.load();
    state->frees_at_call = g_frees.load();
  }
  allocator_type get_allocator() const noexcept { return {}; }
};

using executor_type = asio::io_context::executor_type;
using recv_desc = asio::mmsg::recv_from_message<udp::endpoint>;
using send_desc = asio::mmsg::send_to_message<udp::endpoint>;

// Expose the base do_perform with an empty completion function.
template <kind K, class M>
struct test_base : reactive_mmsg_op_base<K, M> {
  static void empty_complete(void*, asio::detail::operation*,
                             const asio::error_code&, std::size_t) {}
  test_base(asio::detail::socket_type s, std::span<M> msgs)
      : reactive_mmsg_op_base<K, M>(s, msgs, &empty_complete) {}
};

// R01: base construction and receive do_perform.
int run_r01() {
  asio::io_context io;
  const udp::endpoint loopback(asio::ip::address_v4::loopback(), 0);
  socket_t sender(io, loopback);
  socket_t receiver(io, loopback);

  std::array<char, 8> storage{};
  std::array<recv_desc, 1> msgs{};
  msgs[0].buffers = asio::buffer(storage);
  msgs[0].bytes_transferred = 777;
  msgs[0].flags = 55;
  msgs[0].source = udp::endpoint(asio::ip::address_v4::loopback(), 9999);
  const auto sentinel_source = msgs[0].source;

  test_base<kind::recv_from, recv_desc> op(
      obj_of(receiver).get_implementation().socket_, std::span<recv_desc>(msgs));

  // Empty queue: not_done.
  if (op.perform() != asio::detail::reactor_op::not_done)
    return 1;

  // Feed one packet: done, ec cleared, count 1.
  const std::array<char, 3> payload{'o', 'n', 'e'};
  sender.send_to(asio::buffer(payload), receiver.local_endpoint());
  op.ec_ = asio::error::invalid_argument;
  if (op.perform() != asio::detail::reactor_op::done)
    return 2;
  if (op.ec_)
    return 3;
  if (op.bytes_transferred_ != 1)
    return 4;
  // User metadata is still a sentinel; only commit writes it.
  if (msgs[0].bytes_transferred != 777 || msgs[0].flags != 55 ||
      msgs[0].source != sentinel_source)
    return 5;

  return 0;
}

// R02: send branch, resolve/commit, invalid fd.
int run_r02() {
  asio::io_context io;
  const udp::endpoint loopback(asio::ip::address_v4::loopback(), 0);
  socket_t sender(io, loopback);
  socket_t recv1(io, loopback);
  socket_t recv2(io, loopback);

  std::array<char, 2> p1{'a', 'b'};
  std::array<char, 2> p2{'c', 'd'};
  std::array<send_desc, 2> msgs{};
  msgs[0].buffers = asio::buffer(p1);
  msgs[0].destination = recv1.local_endpoint();
  msgs[1].buffers = asio::buffer(p2);
  msgs[1].destination = recv2.local_endpoint();

  test_base<kind::send_to, send_desc> op(
      obj_of(sender).get_implementation().socket_, std::span<send_desc>(msgs));
  if (op.perform() != asio::detail::reactor_op::done)
    return 1;
  if (op.ec_ || op.bytes_transferred_ != 2)
    return 2;

  // resolve ignores the scheduler arguments.
  auto r = op.resolve(asio::error_code(), 999);
  if (r.ec || r.count != 2)
    return 3;

  // Only commit writes the two descriptors.
  op.commit(2);
  if (msgs[0].bytes_transferred != 2 || msgs[1].bytes_transferred != 2)
    return 4;

  std::array<char, 4> b1{};
  std::array<char, 4> b2{};
  udp::endpoint from1, from2;
  if (recv1.receive_from(asio::buffer(b1), from1) != 2)
    return 5;
  if (recv2.receive_from(asio::buffer(b2), from2) != 2)
    return 6;
  if (b1[0] != 'a' || b1[1] != 'b' || b2[0] != 'c' || b2[1] != 'd')
    return 7;

  // Invalid fd: done, bad_descriptor, 0.
  {
    std::array<char, 2> p{'x', 'y'};
    std::array<send_desc, 1> one{};
    one[0].buffers = asio::buffer(p);
    one[0].destination = recv1.local_endpoint();
    test_base<kind::send_to, send_desc> bad(
        asio::detail::invalid_socket, std::span<send_desc>(one));
    if (bad.perform() != asio::detail::reactor_op::done)
      return 8;
    if (bad.ec_ != asio::error::bad_descriptor || bad.bytes_transferred_ != 0)
      return 9;
    auto br = bad.resolve(asio::error_code(), 999);
    if (br.ec != asio::error::bad_descriptor || br.count != 0)
      return 10;
  }

  return 0;
}

// R03: handler layer — destroy after success commits nothing and calls no one;
// a normal complete releases the op before the handler runs.
int run_r03() {
  asio::io_context io;
  const udp::endpoint loopback(asio::ip::address_v4::loopback(), 0);
  socket_t sender(io, loopback);
  socket_t receiver(io, loopback);

  using op_t = reactive_mmsg_op<kind::recv_from, recv_desc, recording_handler,
                                executor_type>;

  // First op: successful perform then destroy() -> no commit, no callback.
  {
    g_op_alive = 0;
    record_state state;
    recording_handler h(&state);
    std::array<char, 8> storage{};
    std::array<recv_desc, 1> msgs{};
    msgs[0].buffers = asio::buffer(storage);
    msgs[0].bytes_transferred = 333;

    typename op_t::ptr p{asio::detail::addressof(h), op_t::ptr::allocate(h),
                         nullptr};
    p.p = new (p.v) op_t(obj_of(receiver).get_implementation().socket_,
                         std::span<recv_desc>(msgs), h, io.get_executor());
    ++g_op_alive;
    auto* raw = p.p;
    p.v = p.p = nullptr; // ownership stays with the test until destroy()

    const std::array<char, 2> payload{'h', 'i'};
    sender.send_to(asio::buffer(payload), receiver.local_endpoint());
    if (raw->perform() != asio::detail::reactor_op::done)
      return 1;

    raw->destroy();
    --g_op_alive;

    if (state.calls != 0)
      return 2;
    if (msgs[0].bytes_transferred != 333)
      return 3;
  }

  // Second op: normal complete runs the handler after the op is freed.
  {
    g_op_alive = 0;
    g_frees = 0;
    record_state state;
    recording_handler h(&state);
    std::array<char, 8> storage{};
    std::array<recv_desc, 1> msgs{};
    msgs[0].buffers = asio::buffer(storage);

    typename op_t::ptr p{asio::detail::addressof(h), op_t::ptr::allocate(h),
                         nullptr};
    p.p = new (p.v) op_t(obj_of(receiver).get_implementation().socket_,
                         std::span<recv_desc>(msgs), h, io.get_executor());
    auto* raw = p.p;
    p.v = p.p = nullptr;

    const std::array<char, 3> payload{'o', 'k', '!'};
    sender.send_to(asio::buffer(payload), receiver.local_endpoint());
    if (raw->perform() != asio::detail::reactor_op::done)
      return 4;
    // complete() with a non-null owner runs the normal path.
    raw->complete(reinterpret_cast<void*>(1), asio::error_code(), 0);
    io.run();

    if (state.calls != 1 || state.count != 1 || state.ec)
      return 5;
    // The op's storage was freed before the handler ran.
    if (state.frees_at_call < 1)
      return 6;
    if (msgs[0].bytes_transferred != 3)
      return 7;
  }

  return 0;
}

// Test slot wrapper forwarding emplace to the real slot and recording the
// returned object address.
struct test_slot {
  asio::cancellation_slot real;
  void* last_emplaced = nullptr;
  int emplace_calls = 0;

  bool is_connected() const noexcept { return real.is_connected(); }

  template <class T, class... Args>
  T& emplace(Args&&... args) {
    ++emplace_calls;
    T& ref = real.template emplace<T>(std::forward<Args>(args)...);
    last_emplaced = &ref;
    return ref;
  }
};

// R04: op_type and arm_cancel.
int run_r04() {
  asio::io_context io;
  const udp::endpoint loopback(asio::ip::address_v4::loopback(), 0);
  socket_t s(io, loopback);
  auto& svc = asio::use_service<reactive_mmsg_service<udp>>(io);
  auto& impl = obj_of(s).get_implementation();

  // op_type: read for receives, write for sends.
  if (svc.op_type<kind::recv_from>() != asio::detail::reactor::read_op)
    return 1;
  if (svc.op_type<kind::recv>() != asio::detail::reactor::read_op)
    return 2;
  if (svc.op_type<kind::send_to>() != asio::detail::reactor::write_op)
    return 3;
  if (svc.op_type<kind::send>() != asio::detail::reactor::write_op)
    return 4;
  if (svc.op_type<kind::recv_from>() == svc.op_type<kind::send_to>())
    return 5;

  std::array<char, 8> storage{};
  std::array<recv_desc, 1> msgs{};
  msgs[0].buffers = asio::buffer(storage);
  test_base<kind::recv_from, recv_desc> op(impl.socket_,
                                           std::span<recv_desc>(msgs));

  // Unconnected slot: key stays null.
  {
    test_slot unconnected;
    svc.arm_cancel<kind::recv_from>(impl, op, unconnected);
    if (op.cancellation_key_ != nullptr)
      return 6;
    if (unconnected.emplace_calls != 0)
      return 7;
  }

  // Connected slot: key equals the emplaced object address.
  {
    asio::cancellation_signal sig;
    test_slot connected;
    connected.real = sig.slot();
    svc.arm_cancel<kind::recv_from>(impl, op, connected);
    if (connected.emplace_calls != 1)
      return 8;
    if (connected.last_emplaced == nullptr)
      return 9;
    if (op.cancellation_key_ != connected.last_emplaced)
      return 10;
    if (op.cancellation_key_ == &op)
      return 11;
  }

  return 0;
}

// R05 (R05-R2): start callback selection — default/explicit immediate x
// noop/pre-queued packet, plus a fifth default-pending group that restores
// the direct start suspend-then-wake control. Each scenario uses fresh
// io/other contexts, a stable local I/O executor, a real reactive_mmsg_op
// handed over once through release_op to svc.start<kind::recv_from>, and a
// bounded drain that keeps polling until both contexts have no runnable work
// after the first callback, so a spurious second completion is detected.
int run_r05() {
  const udp::endpoint loopback(asio::ip::address_v4::loopback(), 0);

  struct outcome_rec {
    int calls = 0;
    asio::error_code ec{};
    std::size_t count = 0;
    bool in_io = false;
    bool in_other = false;
    bool in_initiate_stack = false;
    std::size_t written = 0;
    udp::endpoint source{};
  };

  struct drain_report {
    int first_calls = 0;
    int final_calls = 0;
    std::size_t polled = 0;
    bool timed_out = false;
  };

  // Bounded alternating driver: restarts stopped contexts, polls one handler
  // at a time, and continues until both contexts have no runnable work even
  // after the first callback (so a second completion is observed, not
  // missed). Never blocks on run().
  auto drive_to_quiescence = [](outcome_rec& rec, asio::io_context& io,
                                asio::io_context& other,
                                drain_report* report = nullptr) {
    drain_report local;
    bool quiescent = false;
    for (int i = 0; i < 10000; ++i) {
      if (io.stopped())
        io.restart();
      if (other.stopped())
        other.restart();
      const std::size_t n = io.poll_one();
      const std::size_t m = other.poll_one();
      local.polled += n + m;
      if (local.first_calls == 0 && rec.calls > 0)
        local.first_calls = rec.calls;
      if (n == 0 && m == 0) {
        if (io.stopped() && other.stopped()) {
          quiescent = true;
          break;
        }
        if (!io.poll() && !other.poll()) {
          quiescent = true;
          break;
        }
      }
    }
    local.final_calls = rec.calls;
    local.timed_out = !quiescent;
    if (report)
      *report = local;
    return local;
  };

  // Driver self-check: two posted counting tasks must both be observed; a
  // single-task scenario reports final_calls==1 and a non-quiescent timeout
  // is reported as timed_out.
  {
    asio::io_context io;
    asio::io_context other;
    outcome_rec rec;
    int tasks = 0;
    asio::post(io, [&] { ++tasks; ++rec.calls; });
    asio::post(io, [&] { ++tasks; ++rec.calls; });
    drain_report rep;
    drive_to_quiescence(rec, io, other, &rep);
    std::fprintf(stderr,
                 "R05 [driver-selfcheck] tasks=%d first_calls=%d final_calls=%d "
                 "polled=%zu timed_out=%d\n",
                 tasks, rep.first_calls, rep.final_calls, rep.polled,
                 rep.timed_out ? 1 : 0);
    if (tasks != 2 || rep.first_calls < 1 || rep.final_calls != 2 ||
        rep.timed_out) {
      std::fprintf(stderr,
                   "R05 [driver-selfcheck] expected tasks=2 final_calls=2 "
                   "timed_out=0; got tasks=%d first_calls=%d final_calls=%d "
                   "timed_out=%d\n",
                   tasks, rep.first_calls, rep.final_calls,
                   rep.timed_out ? 1 : 0);
      return 15;
    }
  }

  // Scenario matrix: 0 default+noop, 1 default+pre-queued,
  //                  2 explicit+noop, 3 explicit+pre-queued,
  //                  4 default-pending (empty queue, suspended then woken).
  for (int scenario = 0; scenario < 5; ++scenario) {
    const bool explicit_immediate = (scenario == 2 || scenario == 3);
    const bool noop = (scenario == 0 || scenario == 2);
    const bool pending = (scenario == 4);
    const char* name = (scenario == 0)   ? "default-noop"
                       : (scenario == 1) ? "default-queued"
                       : (scenario == 2) ? "explicit-noop"
                       : (scenario == 3) ? "explicit-queued"
                                         : "default-pending";

    asio::io_context io;
    asio::io_context other;
    socket_t sender(io, loopback);
    socket_t receiver(io, loopback);
    auto& svc = asio::use_service<reactive_mmsg_service<udp>>(io);
    auto& receiver_impl = obj_of(receiver).get_implementation();

    std::array<char, 8> storage{};
    std::array<recv_desc, 1> msgs{};
    msgs[0].buffers = asio::buffer(storage);
    msgs[0].bytes_transferred = 777;
    msgs[0].flags = 55;
    msgs[0].source = udp::endpoint(asio::ip::address_v4::loopback(), 9999);
    const auto sentinel_source = msgs[0].source;

    const udp::endpoint sender_ep = sender.local_endpoint();
    const std::array<char, 4> payload{'p', 'r', 'e', 'q'};
    if (!noop && !pending) {
      sender.send_to(asio::buffer(payload), receiver.local_endpoint());
      asio::error_code avail_ec;
      if (receiver.available(avail_ec) == 0 || avail_ec) {
        std::fprintf(stderr,
                     "R05 [%s] precondition: packet not readable before start "
                     "(available=%zu ec=%s)\n",
                     name, receiver.available(avail_ec),
                     mmsg_test::ec_text(avail_ec).c_str());
        return 20 + scenario;
      }
    }

    outcome_rec rec;
    bool initiate_marked = true;
    auto make_handler = [&](asio::io_context& io_ref,
                            asio::io_context& other_ref) {
      return [&rec, &io_ref, &other_ref, &initiate_marked, &msgs](
                 asio::error_code ec, std::size_t n) {
        ++rec.calls;
        rec.ec = ec;
        rec.count = n;
        rec.in_io = io_ref.get_executor().running_in_this_thread() != 0;
        rec.in_other = other_ref.get_executor().running_in_this_thread() != 0;
        rec.in_initiate_stack = initiate_marked;
        rec.written = msgs[0].bytes_transferred;
        rec.source = msgs[0].source;
      };
    };

    const executor_type io_ex = io.get_executor();
    if (!explicit_immediate) {
      auto h = make_handler(io, other);
      using op_t = reactive_mmsg_op<kind::recv_from, recv_desc, decltype(h),
                                    executor_type>;
      typename op_t::ptr p{asio::detail::addressof(h), op_t::ptr::allocate(h),
                           nullptr};
      p.p = new (p.v) op_t(receiver_impl.socket_, std::span<recv_desc>(msgs),
                           h, io_ex);
      if (noop)
        p.p->ec_ = asio::error::invalid_argument;
      auto* raw = asio::mmsg::detail::release_op<op_t>(p);
      svc.start<kind::recv_from>(receiver_impl, raw, false, noop, io_ex);
      initiate_marked = false;
      const int calls_after_start = rec.calls;
      if (calls_after_start != 0) {
        std::fprintf(stderr,
                     "R05 [%s] expected calls=0 immediately after start; got "
                     "%d\n",
                     name, calls_after_start);
        return 30 + scenario;
      }
      if (pending) {
        // Non-blocking probe: no queued work yet, so nothing completes.
        const int probe = static_cast<int>(io.poll_one());
        if (probe != 0 || rec.calls != 0) {
          std::fprintf(stderr,
                       "R05 [%s] expected no work before packet: probe=%d "
                       "calls=%d\n",
                       name, probe, rec.calls);
          return 44;
        }
        // Now post the single packet; the suspended op wakes on io.
        asio::post(io, [&] {
          sender.send_to(asio::buffer(payload), receiver.local_endpoint());
        });
      }
      drain_report rep;
      drive_to_quiescence(rec, io, other, &rep);
      std::fprintf(stderr,
                   "R05 [%s] calls_after_start=%d first_calls=%d "
                   "final_calls=%d polled=%zu timed_out=%d\n",
                   name, calls_after_start, rep.first_calls, rep.final_calls,
                   rep.polled, rep.timed_out ? 1 : 0);
      if (rep.timed_out || rep.final_calls != 1) {
        std::fprintf(stderr,
                     "R05 [%s] expected quiescent drain with exactly 1 "
                     "completion; timed_out=%d final_calls=%d\n",
                     name, rep.timed_out ? 1 : 0, rep.final_calls);
        return 45 + scenario;
      }
    } else {
      auto base = make_handler(io, other);
      auto bound = asio::bind_immediate_executor(other.get_executor(), base);
      using op_t = reactive_mmsg_op<kind::recv_from, recv_desc,
                                    decltype(bound), executor_type>;
      typename op_t::ptr p{asio::detail::addressof(bound),
                           op_t::ptr::allocate(bound), nullptr};
      p.p = new (p.v) op_t(receiver_impl.socket_, std::span<recv_desc>(msgs),
                           bound, io_ex);
      if (noop)
        p.p->ec_ = asio::error::invalid_argument;
      auto* raw = asio::mmsg::detail::release_op<op_t>(p);
      svc.start<kind::recv_from>(receiver_impl, raw, false, noop, io_ex);
      initiate_marked = false;
      const int calls_after_start = rec.calls;
      if (calls_after_start != 0) {
        std::fprintf(stderr,
                     "R05 [%s] expected calls=0 immediately after start; got "
                     "%d\n",
                     name, calls_after_start);
        return 40 + scenario;
      }
      drain_report rep;
      drive_to_quiescence(rec, io, other, &rep);
      std::fprintf(stderr,
                   "R05 [%s] calls_after_start=%d first_calls=%d "
                   "final_calls=%d polled=%zu timed_out=%d\n",
                   name, calls_after_start, rep.first_calls, rep.final_calls,
                   rep.polled, rep.timed_out ? 1 : 0);
      if (rep.timed_out || rep.final_calls != 1) {
        std::fprintf(stderr,
                     "R05 [%s] expected quiescent drain with exactly 1 "
                     "completion; timed_out=%d final_calls=%d\n",
                     name, rep.timed_out ? 1 : 0, rep.final_calls);
        return 46 + scenario;
      }
    }

    std::fprintf(stderr,
                 "R05 [%s] calls=%d ec=%s n=%zu in_io=%d in_other=%d "
                 "in_initiate=%d written=%zu source_port=%u\n",
                 name, rec.calls, mmsg_test::ec_text(rec.ec).c_str(),
                 rec.count, rec.in_io ? 1 : 0, rec.in_other ? 1 : 0,
                 rec.in_initiate_stack ? 1 : 0, rec.written, rec.source.port());
    if (rec.calls != 1) {
      std::fprintf(stderr, "R05 [%s] expected 1 completion; got %d\n", name,
                   rec.calls);
      return 50 + scenario;
    }
    if (rec.in_initiate_stack) {
      std::fprintf(stderr, "R05 [%s] completion ran on initiation stack\n",
                   name);
      return 60 + scenario;
    }
    if (explicit_immediate) {
      if (!rec.in_other || rec.in_io) {
        std::fprintf(stderr,
                     "R05 [%s] expected completion on other only; in_io=%d "
                     "in_other=%d\n",
                     name, rec.in_io ? 1 : 0, rec.in_other ? 1 : 0);
        return 70 + scenario;
      }
    } else {
      if (!rec.in_io || rec.in_other) {
        std::fprintf(stderr,
                     "R05 [%s] expected completion on io only; in_io=%d "
                     "in_other=%d\n",
                     name, rec.in_io ? 1 : 0, rec.in_other ? 1 : 0);
        return 80 + scenario;
      }
    }
    if (noop) {
      if (rec.ec != asio::error::invalid_argument || rec.count != 0) {
        std::fprintf(stderr,
                     "R05 [%s] expected (invalid_argument,0); got (%s,%zu)\n",
                     name, mmsg_test::ec_text(rec.ec).c_str(), rec.count);
        return 90 + scenario;
      }
      if (msgs[0].bytes_transferred != 777 || msgs[0].flags != 55 ||
          msgs[0].source != sentinel_source) {
        std::fprintf(stderr,
                     "R05 [%s] noop wrote back metadata: bytes=%zu flags=%d "
                     "port=%u\n",
                     name, msgs[0].bytes_transferred,
                     static_cast<int>(msgs[0].flags), msgs[0].source.port());
        return 95 + scenario;
      }
    } else {
      if (rec.ec || rec.count != 1) {
        std::fprintf(stderr, "R05 [%s] expected ({},1); got (%s,%zu)\n", name,
                     mmsg_test::ec_text(rec.ec).c_str(), rec.count);
        return 100 + scenario;
      }
      if (msgs[0].bytes_transferred != 4 || msgs[0].flags != 0 ||
          std::string_view(storage.data(), 4) != "preq") {
        std::fprintf(stderr,
                     "R05 [%s] slot mismatch: bytes=%zu flags=%d text=%.4s\n",
                     name, msgs[0].bytes_transferred,
                     static_cast<int>(msgs[0].flags), storage.data());
        return 105 + scenario;
      }
      if (msgs[0].source != sender_ep) {
        std::fprintf(stderr,
                     "R05 [%s] source port=%u expected=%u\n", name,
                     msgs[0].source.port(), sender_ep.port());
        return 110 + scenario;
      }
    }
  }

  return 0;
}

// R06: async_some<recv_from> suspend/wake and two small-slot rounds.
int run_r06() {
  asio::io_context io;
  const udp::endpoint loopback(asio::ip::address_v4::loopback(), 0);
  socket_t sender(io, loopback);
  socket_t receiver(io, loopback);
  auto& svc = asio::use_service<reactive_mmsg_service<udp>>(io);
  auto& impl = obj_of(receiver).get_implementation();

  std::array<char, 8> storage{};
  std::array<recv_desc, 1> msgs{};
  msgs[0].buffers = asio::buffer(storage);

  record_state state;
  recording_handler h(&state);
  svc.async_some<kind::recv_from>(impl, std::span<recv_desc>(msgs), 0, h,
                                  io.get_executor());
  // Suspended: nothing yet.
  if (state.calls != 0)
    return 1;

  const std::array<char, 3> payload{'a', 'b', 'c'};
  asio::post(io, [&] {
    sender.send_to(asio::buffer(payload), receiver.local_endpoint());
  });
  io.run();
  if (state.calls != 1 || state.count != 1 || state.ec)
    return 2;
  if (msgs[0].bytes_transferred != 3 ||
      std::string_view(storage.data(), 3) != "abc")
    return 3;

  // Two rounds with small slots; remaining packets do not rely on a new edge.
  io.restart();
  for (int i = 0; i < 4; ++i) {
    const std::array<char, 1> p{static_cast<char>('0' + i)};
    sender.send_to(asio::buffer(p), receiver.local_endpoint());
  }
  int rounds = 0;
  std::size_t total = 0;
  while (total < 4 && rounds < 4) {
    std::array<char, 8> s2{};
    std::array<recv_desc, 1> m2{};
    m2[0].buffers = asio::buffer(s2);
    record_state st2;
    recording_handler h2(&st2);
    svc.async_some<kind::recv_from>(impl, std::span<recv_desc>(m2), 0, h2,
                                    io.get_executor());
    io.run();
    if (st2.calls != 1)
      return 4;
    if (st2.ec)
      return 5;
    total += st2.count;
    ++rounds;
    io.restart();
  }
  if (total != 4)
    return 6;

  return 0;
}

// R07: async_some<send_to> — two packets in one completion; invalid flags
// noop; default and custom immediate executor.
int run_r07() {
  asio::io_context io;
  const udp::endpoint loopback(asio::ip::address_v4::loopback(), 0);
  socket_t sender(io, loopback);
  socket_t recv1(io, loopback);
  socket_t recv2(io, loopback);
  auto& svc = asio::use_service<reactive_mmsg_service<udp>>(io);
  auto& impl = obj_of(sender).get_implementation();

  std::array<char, 2> p1{'a', 'b'};
  std::array<char, 2> p2{'c', 'd'};
  std::array<send_desc, 2> msgs{};
  msgs[0].buffers = asio::buffer(p1);
  msgs[0].destination = recv1.local_endpoint();
  msgs[1].buffers = asio::buffer(p2);
  msgs[1].destination = recv2.local_endpoint();

  {
    record_state state;
    recording_handler h(&state);
    svc.async_some<kind::send_to>(impl, std::span<send_desc>(msgs), 0, h,
                                  io.get_executor());
    io.run();
    if (state.calls != 1 || state.count != 2 || state.ec)
      return 1;
    if (msgs[0].bytes_transferred != 2 || msgs[1].bytes_transferred != 2)
      return 2;
  }

  std::array<char, 8> b1{};
  std::array<char, 8> b2{};
  udp::endpoint from1, from2;
  if (recv1.receive_from(asio::buffer(b1), from1) != 2)
    return 3;
  if (recv2.receive_from(asio::buffer(b2), from2) != 2)
    return 4;

  // Invalid flags: noop, nothing sent.
  {
    io.restart();
    record_state state;
    recording_handler h(&state);
    std::array<send_desc, 1> one{};
    one[0].buffers = asio::buffer(p1);
    one[0].destination = recv1.local_endpoint();
    svc.async_some<kind::send_to>(impl, std::span<send_desc>(one), 1, h,
                                  io.get_executor());
    io.run();
    if (state.calls != 1 || state.ec != asio::error::invalid_argument ||
        state.count != 0)
      return 5;
    recv1.non_blocking(true);
    std::array<char, 8> probe_buf{};
    udp::endpoint probe_from;
    asio::error_code probe_ec;
    recv1.receive_from(asio::buffer(probe_buf), probe_from, 0, probe_ec);
    if (probe_ec != asio::error::would_block)
      return 6;
  }

  // Explicit custom immediate executor: handler runs on the bound executor.
  {
    io.restart();
    asio::io_context other_io;
    record_state state;
    auto bound = asio::bind_immediate_executor(
        other_io.get_executor(), recording_handler(&state));
    using bound_handler = decltype(bound);
    std::array<send_desc, 1> one{};
    one[0].buffers = asio::buffer(p1);
    one[0].destination = recv1.local_endpoint();
    svc.async_some<kind::send_to>(impl, std::span<send_desc>(one), 0, bound,
                                  io.get_executor());
    if (state.calls != 0)
      return 7;
    other_io.run();
    if (state.calls != 1)
      return 8;
  }

  return 0;
}

// R08 (FX06 follow-up): cancellation and destruction of a suspended read.
// Cancellation group: real signal, real async_some<recv_from>, exactly one
// (operation_aborted,0). Abandon group: outer log/resource/buffers/descriptors
// and non-zero three-field snapshots; inner local_io with a handler bound to
// the tracking allocator; after initiation the test's own resource reference
// is dropped, the target op is verified active with 0 callbacks, then the
// whole inner scope exits without sending, cancelling or running. Outside:
// 0 callbacks, metadata untouched, at least one target allocation, all freed,
// resource destructor exactly once.
int run_r08() {
  using mmsg_test::allocation_log;
  using mmsg_test::tracking_allocator;
  const udp::endpoint loopback(asio::ip::address_v4::loopback(), 0);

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

  struct r08_resource {
    int* dtor_count;
    explicit r08_resource(int* c) : dtor_count(c) {}
    r08_resource(r08_resource&& o) noexcept : dtor_count(o.dtor_count) {
      o.dtor_count = nullptr;
    }
    r08_resource& operator=(r08_resource&&) = delete;
    r08_resource(const r08_resource&) = delete;
    r08_resource& operator=(const r08_resource&) = delete;
    ~r08_resource() {
      if (dtor_count)
        ++*dtor_count;
    }
  };

  // Cancellation: suspended read completed with operation_aborted, 0.
  {
    asio::io_context io;
    socket_t receiver(io, loopback);
    auto& svc = asio::use_service<reactive_mmsg_service<udp>>(io);
    auto& impl = obj_of(receiver).get_implementation();

    asio::cancellation_signal sig;
    record_state state;
    cancellable_handler h{&state, sig.slot()};
    std::array<char, 8> storage{};
    std::array<recv_desc, 1> msgs{};
    msgs[0].buffers = asio::buffer(storage);

    svc.async_some<kind::recv_from>(impl, std::span<recv_desc>(msgs), 0, h,
                                    io.get_executor());
    if (state.calls != 0) {
      std::fprintf(stderr,
                   "R08 [cancel] callback ran at initiation (calls=%d)\n",
                   state.calls);
      return 1;
    }
    sig.emit(asio::cancellation_type::terminal);
    io.run();
    std::fprintf(stderr, "R08 [cancel] calls=%d ec=%s n=%zu\n", state.calls,
                 mmsg_test::ec_text(state.ec).c_str(), state.count);
    if (state.calls != 1) {
      std::fprintf(stderr, "R08 [cancel] expected 1 callback; got %d\n",
                   state.calls);
      return 2;
    }
    if (state.ec != asio::error::operation_aborted || state.count != 0) {
      std::fprintf(stderr,
                   "R08 [cancel] expected (operation_aborted,0); got (%s,%zu)\n",
                   mmsg_test::ec_text(state.ec).c_str(), state.count);
      return 3;
    }
  }

  // Destruction: suspended read then destroy the context without sending.
  {
    allocation_log log;
    record_state state;
    std::array<char, 8> storage{};
    std::array<recv_desc, 1> msgs{};
    msgs[0].buffers = asio::buffer(storage);
    msgs[0].bytes_transferred = 777;
    msgs[0].flags = 55;
    msgs[0].source = udp::endpoint(asio::ip::address_v4::loopback(), 9999);
    const auto sentinel_source = msgs[0].source;
    std::size_t target_seq = 0;
    bool target_alive_after_start = false;
    int dtor_count = 0;
    auto res = std::make_shared<r08_resource>(&dtor_count);

    {
      asio::io_context local_io;
      socket_t local_receiver(local_io, loopback);
      auto& local_svc = asio::use_service<reactive_mmsg_service<udp>>(local_io);
      auto& local_impl = obj_of(local_receiver).get_implementation();

      struct abandon_handler {
        record_state* state;
        allocation_log* log;
        std::size_t* seq;
        std::shared_ptr<r08_resource> resource;
        void operator()(asio::error_code ec, std::size_t n) const {
          ++state->calls;
          state->ec = ec;
          state->count = n;
        }
      };

      auto bound = asio::bind_allocator(
          tracking_allocator<char>{&log},
          abandon_handler{&state, &log, &target_seq, res});
      const std::size_t before = log.next_seq_number();
      local_svc.async_some<kind::recv_from>(
          local_impl, std::span<recv_desc>(msgs), 0, bound,
          local_io.get_executor());
      res.reset(); // only the handler owns the resource now

      if (!log.unique_target_since(before, target_seq)) {
        std::fprintf(stderr,
                     "R08 [abandon] expected exactly one target op allocation "
                     "after seq %zu\n",
                     before);
        for (const auto& e : log.snapshot_events())
          std::fprintf(stderr,
                       "R08 [abandon]   seq=%zu bytes=%zu target=%d freed=%d\n",
                       e.seq, e.bytes, e.target ? 1 : 0, e.freed ? 1 : 0);
        return 14;
      }
      target_alive_after_start = !log.is_freed(target_seq);
      if (state.calls != 0) {
        std::fprintf(stderr,
                     "R08 [abandon] callback ran at initiation (calls=%d)\n",
                     state.calls);
        return 4;
      }
      if (!target_alive_after_start) {
        std::fprintf(stderr,
                     "R08 [abandon] target seq=%zu already freed at initiation\n",
                     target_seq);
        return 15;
      }
      // local_io is destroyed with the op still suspended.
    }

    const bool target_freed_after_scope = log.is_freed(target_seq);
    std::fprintf(stderr,
                 "R08 [abandon] target_seq=%zu alive_after_start=%d "
                 "freed_after_scope=%d calls=%d dtor_count=%d alive=%d "
                 "bytes=%zu flags=%d source_port=%u\n",
                 target_seq, target_alive_after_start ? 1 : 0,
                 target_freed_after_scope ? 1 : 0, state.calls, dtor_count,
                 log.alive, msgs[0].bytes_transferred,
                 static_cast<int>(msgs[0].flags), msgs[0].source.port());
    for (const auto& e : log.snapshot_events())
      std::fprintf(stderr,
                   "R08 [abandon]   seq=%zu bytes=%zu target=%d freed=%d\n",
                   e.seq, e.bytes, e.target ? 1 : 0, e.freed ? 1 : 0);
    if (state.calls != 0) {
      std::fprintf(stderr, "R08 [abandon] expected 0 callbacks; got %d\n",
                   state.calls);
      return 5;
    }
    if (msgs[0].bytes_transferred != 777 || msgs[0].flags != 55 ||
        msgs[0].source != sentinel_source) {
      std::fprintf(stderr,
                   "R08 [abandon] sentinel changed: bytes=%zu flags=%d "
                   "port=%u\n",
                   msgs[0].bytes_transferred,
                   static_cast<int>(msgs[0].flags), msgs[0].source.port());
      return 16;
    }
    if (!target_alive_after_start || !target_freed_after_scope) {
      std::fprintf(stderr,
                   "R08 [abandon] target lifetime wrong: alive_after_start=%d "
                   "freed_after_scope=%d\n",
                   target_alive_after_start ? 1 : 0,
                   target_freed_after_scope ? 1 : 0);
      return 17;
    }
    if (dtor_count != 1) {
      std::fprintf(stderr,
                   "R08 [abandon] resource dtor_count=%d expected 1\n",
                   dtor_count);
      return 18;
    }
    if (log.events.empty() || !log.balanced()) {
      std::fprintf(stderr,
                   "R08 [abandon] allocations not balanced: events=%zu "
                   "alive=%d\n",
                   log.events.size(), log.alive);
      return 19;
    }
  }

  return 0;
}

} // namespace

int main(int argc, char** argv) {
  if (argc != 2)
    return 2;
  const std::string_view id(argv[1]);
  if (id == "R01")
    return run_r01();
  if (id == "R02")
    return run_r02();
  if (id == "R03")
    return run_r03();
  if (id == "R04")
    return run_r04();
  if (id == "R05")
    return run_r05();
  if (id == "R06")
    return run_r06();
  if (id == "R07")
    return run_r07();
  if (id == "R08")
    return run_r08();
  return 1;
}
