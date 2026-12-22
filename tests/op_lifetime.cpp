#include <mmsg/detail/completion.hpp>
#include <asio/bind_executor.hpp>
#include <asio/bind_immediate_executor.hpp>
#include <asio/error.hpp>
#include <asio/io_context.hpp>
#include <atomic>
#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <string_view>
#include <type_traits>
#include <utility>

namespace {

using asio::mmsg::detail::delivery;
using asio::mmsg::detail::finish_op;
using asio::mmsg::detail::outcome;
using asio::mmsg::detail::release_op;
using asio::mmsg::detail::uses_default_immediate_v;

// ---- counting allocator ----
struct alloc_stats {
  static inline int allocs = 0;
  static inline int frees = 0;
  static void reset() {
    allocs = 0;
    frees = 0;
  }
};

template <class T>
struct counting_allocator {
  using value_type = T;
  counting_allocator() = default;
  template <class U>
  counting_allocator(const counting_allocator<U>&) noexcept {}

  T* allocate(std::size_t n) {
    ++alloc_stats::allocs;
    return static_cast<T*>(std::malloc(n * sizeof(T)));
  }
  void deallocate(T* p, std::size_t) noexcept {
    ++alloc_stats::frees;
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

// ---- shared observation state (outlives the op) ----
struct recorder {
  int calls = 0;
  asio::error_code ec{};
  std::size_t count = 0;
  int op_alive_at_call = -1;
  int resolve_calls = 0;
  int commit_calls = 0;
  std::size_t last_commit = 0;
};

static inline std::atomic<int> g_op_alive{0};

struct recording_handler {
  using allocator_type = counting_allocator<char>;
  recorder* rec = nullptr;

  recording_handler() = default;
  explicit recording_handler(recorder* r) : rec(r) {}

  void operator()(asio::error_code ec, std::size_t count) const {
    ++rec->calls;
    rec->ec = ec;
    rec->count = count;
    rec->op_alive_at_call = g_op_alive.load();
  }

  allocator_type get_allocator() const noexcept { return {}; }
};

using executor_type = asio::io_context::executor_type;

// ---- test op ----
// ASIO_DEFINE_HANDLER_PTR expands using the literal template parameter name
// Handler, so the op is templated on it.
template <class Handler, class E = executor_type>
struct test_op : asio::detail::operation {
  using handler_type = Handler;
  using io_executor_type = E;

  ASIO_DEFINE_HANDLER_PTR(test_op);

  Handler handler_;
  asio::detail::handler_work<Handler, E> work_;
  recorder* rec_;

  // Configurable resolve behavior.
  outcome resolved{};

  test_op(Handler& h, const E& ex, outcome r, recorder* rec)
      : asio::detail::operation(&test_op::do_complete),
        handler_(static_cast<Handler&&>(h)),
        work_(handler_, ex),
        rec_(rec),
        resolved(r) {
    ++g_op_alive;
  }

  ~test_op() { --g_op_alive; }

  outcome resolve(const asio::error_code&, std::size_t) {
    ++rec_->resolve_calls;
    return resolved;
  }

  void commit(std::size_t count) {
    ++rec_->commit_calls;
    rec_->last_commit = count;
  }

  static void do_complete(void* owner, asio::detail::operation* base,
                          const asio::error_code& ec, std::size_t bytes) {
    auto* o = static_cast<test_op*>(base);
    finish_op(o, owner ? delivery::normal : delivery::abandon, ec, bytes,
              nullptr);
  }

  static void do_immediate(asio::detail::operation* base, bool,
                           const void* io_ex) {
    auto* o = static_cast<test_op*>(base);
    finish_op(o, delivery::immediate, asio::error_code(), 0, io_ex);
  }
};

using recording_test_op = test_op<recording_handler, executor_type>;

// Allocate and placement-new a test op through Op::ptr.
template <class Op, class Handler>
Op* allocate_op(Handler& h, const executor_type& ex, outcome r,
                recorder* rec) {
  typename Op::ptr p{asio::detail::addressof(h), Op::ptr::allocate(h), nullptr};
  p.p = new (p.v) Op(h, ex, r, rec);
  return release_op<Op>(p);
}

// ---- A01 ----
int run_a01() {
  // uses_default_immediate_v: default handler true; bind_immediate_executor false.
  static_assert(uses_default_immediate_v<recording_handler, executor_type>);
  asio::io_context io;
  auto bound = asio::bind_immediate_executor(io.get_executor(),
                                             recording_handler{});
  static_assert(!uses_default_immediate_v<decltype(bound), executor_type>);

  // release_op clears p/v, returns the original pointer, and does not run the
  // destructor.
  struct guard {
    struct ptr {
      guard* h = nullptr;
      guard* v = nullptr;
      guard* p = nullptr;
      ~ptr() {
        if (p)
          p->destroyed = true;
      }
    };
    bool destroyed = false;
    ~guard() = default;
  };
  guard g{};
  guard::ptr p{};
  p.p = &g;
  p.v = &g;
  guard* raw = &g;
  guard* const returned = release_op<guard>(p);
  if (returned != raw)
    return 1;
  if (p.p != nullptr || p.v != nullptr)
    return 2;
  if (g.destroyed)
    return 3;
  return 0;
}

// FL01: move-only handler that exclusively owns a destruction observer. The
// observer writes the state of the associated "other" context and g_op_alive
// into external storage at the moment the handler is finally destroyed.
struct order_observer {
  asio::io_context* other = nullptr;
  bool* stopped_at_destroy = nullptr;
  int* op_alive_at_destroy = nullptr;
  int* destroyed_count = nullptr;
  ~order_observer() {
    if (other && stopped_at_destroy)
      *stopped_at_destroy = other->stopped();
    if (op_alive_at_destroy)
      *op_alive_at_destroy = g_op_alive.load();
    if (destroyed_count)
      ++*destroyed_count;
  }
};

struct move_only_probe_handler {
  using allocator_type = counting_allocator<char>;
  std::unique_ptr<order_observer> obs;
  recorder* rec = nullptr;

  move_only_probe_handler() = default;
  move_only_probe_handler(recorder* r, std::unique_ptr<order_observer> o)
      : obs(std::move(o)), rec(r) {}
  move_only_probe_handler(move_only_probe_handler&&) = default;
  move_only_probe_handler& operator=(move_only_probe_handler&&) = default;
  move_only_probe_handler(const move_only_probe_handler&) = delete;
  move_only_probe_handler& operator=(const move_only_probe_handler&) = delete;

  void operator()(asio::error_code ec, std::size_t n) const {
    ++rec->calls;
    rec->ec = ec;
    rec->count = n;
  }
  allocator_type get_allocator() const noexcept { return {}; }
};

// ---- A02: abandon ----
int run_a02() {
  alloc_stats::reset();
  g_op_alive = 0;
  asio::io_context io;
  recorder rec;
  recording_handler h(&rec);

  auto* op =
      allocate_op<recording_test_op>(h, io.get_executor(), outcome{{}, 5}, &rec);
  if (g_op_alive != 1)
    return 1;

  // destroy() routes through do_complete(owner == nullptr) -> abandon.
  op->destroy();

  if (rec.resolve_calls != 0 || rec.commit_calls != 0)
    return 2;
  if (rec.calls != 0)
    return 3;
  if (g_op_alive != 0)
    return 4;
  if (alloc_stats::allocs != alloc_stats::frees || alloc_stats::allocs == 0)
    return 5;

  // ---- FL01: work must outlive the local handler in the abandon path ----
  {
    alloc_stats::reset();
    g_op_alive = 0;
    asio::io_context io2;
    asio::io_context other; // fresh: no queue, no work
    recorder rec2;
    int destroyed_count = 0;
    bool stopped_at_destroy = true;
    int op_alive_at_destroy = -1;
    auto obs = std::make_unique<order_observer>();
    obs->other = &other;
    obs->stopped_at_destroy = &stopped_at_destroy;
    obs->op_alive_at_destroy = &op_alive_at_destroy;
    obs->destroyed_count = &destroyed_count;
    auto bound = asio::bind_executor(
        other.get_executor(), move_only_probe_handler{&rec2, std::move(obs)});
    using op_t = test_op<decltype(bound), executor_type>;
    auto* op2 = allocate_op<op_t>(bound, io2.get_executor(), outcome{{}, 5},
                                  &rec2);
    if (g_op_alive != 1)
      return 10;

    // Before destroy(): other has work but no queued handlers.
    const std::size_t poll_before_destroy = other.poll();
    const bool stopped_before_destroy = other.stopped();
    if (poll_before_destroy != 0) {
      std::fprintf(stderr,
                   "A02 [work-order] expected poll_before_destroy=0; got %zu\n",
                   poll_before_destroy);
      return 11; // no handler should run
    }
    if (stopped_before_destroy) {
      std::fprintf(stderr,
                   "A02 [work-order] expected other.stopped()=0 before "
                   "destroy; got 1\n");
      return 12; // work must keep it running
    }

    // Contrast: an empty context with no work reports stopped after poll().
    std::size_t empty_poll = 0;
    bool empty_stopped = false;
    {
      asio::io_context empty;
      empty_poll = empty.poll();
      empty_stopped = empty.stopped();
    }
    if (empty_poll != 0 || !empty_stopped) {
      std::fprintf(stderr,
                   "A02 [work-order] empty-context contrast failed: "
                   "poll=%zu stopped=%d expected poll=0 stopped=1\n",
                   empty_poll, empty_stopped ? 1 : 0);
      return 13;
    }

    op2->destroy();

    // Report the real values once, after destroy() returns (never inside the
    // destructor callback, and never reading the released op).
    std::fprintf(stderr,
                 "A02 [work-order] poll_before_destroy=%zu "
                 "stopped_before_destroy=%d empty_poll=%zu empty_stopped=%d "
                 "op_alive_at_destroy=%d stopped_at_destroy=%d "
                 "destroyed_count=%d stopped_after_destroy=%d "
                 "resolve=%d commit=%d calls=%d allocs=%d frees=%d\n",
                 poll_before_destroy, stopped_before_destroy ? 1 : 0,
                 empty_poll, empty_stopped ? 1 : 0, op_alive_at_destroy,
                 stopped_at_destroy ? 1 : 0, destroyed_count,
                 other.stopped() ? 1 : 0, rec2.resolve_calls,
                 rec2.commit_calls, rec2.calls, alloc_stats::allocs,
                 alloc_stats::frees);
    if (rec2.resolve_calls != 0 || rec2.commit_calls != 0) {
      std::fprintf(stderr,
                   "A02 [work-order] expected resolve=0 commit=0; got "
                   "resolve=%d commit=%d\n",
                   rec2.resolve_calls, rec2.commit_calls);
      return 15;
    }
    if (rec2.calls != 0) {
      std::fprintf(stderr, "A02 [work-order] expected calls=0; got %d\n",
                   rec2.calls);
      return 16;
    }
    if (destroyed_count != 1) {
      std::fprintf(stderr,
                   "A02 [work-order] expected destroyed_count=1; got %d\n",
                   destroyed_count);
      return 17;
    }
    // At the moment the handler is destroyed the op is already released.
    if (op_alive_at_destroy != 0) {
      std::fprintf(stderr,
                   "A02 [work-order] expected op_alive_at_destroy=0; got %d\n",
                   op_alive_at_destroy);
      return 18;
    }
    // The work must outlive the local handler: when the handler is destroyed
    // other must still not be stopped (the last work is released after).
    if (stopped_at_destroy) {
      std::fprintf(stderr,
                   "A02 [work-order] expected stopped_at_destroy=0; got 1\n");
      return 19;
    }
    // After destroy() returns the last work was released -> stopped.
    if (!other.stopped()) {
      std::fprintf(stderr,
                   "A02 [work-order] expected stopped_after_destroy=1; got "
                   "0\n");
      return 21;
    }
    // run() is bounded (stopped context returns immediately).
    other.restart();
    other.run();
    if (alloc_stats::allocs != alloc_stats::frees || alloc_stats::allocs == 0) {
      std::fprintf(stderr,
                   "A02 [work-order] allocation imbalance: allocs=%d frees=%d\n",
                   alloc_stats::allocs, alloc_stats::frees);
      return 20;
    }
  }

  return 0;
}

// ---- A03: normal ----
int run_a03() {
  alloc_stats::reset();
  g_op_alive = 0;
  asio::io_context io;
  recorder rec;
  recording_handler h(&rec);

  // resolve returns count = 2 even though the native bytes argument differs.
  auto* op =
      allocate_op<recording_test_op>(h, io.get_executor(), outcome{{}, 2}, &rec);
  op->complete(reinterpret_cast<void*>(1), asio::error_code(), 999);

  io.run();

  if (rec.calls != 1)
    return 1;
  if (rec.count != 2)
    return 2;
  if (rec.ec)
    return 3;
  if (rec.commit_calls != 1 || rec.last_commit != 2)
    return 4;
  // The op is already destroyed when the handler runs.
  if (rec.op_alive_at_call != 0)
    return 5;
  if (alloc_stats::allocs != alloc_stats::frees || alloc_stats::allocs == 0)
    return 6;

  // Error is not committed.
  {
    recorder rec_err;
    recording_handler h_err(&rec_err);
    auto* op_err = allocate_op<recording_test_op>(
        h_err, io.get_executor(), outcome{asio::error::invalid_argument, 0},
        &rec_err);
    op_err->complete(reinterpret_cast<void*>(1), asio::error::invalid_argument,
                     0);
    io.restart();
    io.run();
    if (rec_err.calls != 1)
      return 7;
    if (rec_err.ec != asio::error::invalid_argument)
      return 8;
    if (rec_err.commit_calls != 0)
      return 9;
  }

  // Empty success ({}, 0) is not committed.
  {
    recorder rec_empty;
    recording_handler h_empty(&rec_empty);
    auto* op_empty = allocate_op<recording_test_op>(
        h_empty, io.get_executor(), outcome{{}, 0}, &rec_empty);
    op_empty->complete(reinterpret_cast<void*>(1), asio::error_code(), 0);
    io.restart();
    io.run();
    if (rec_empty.calls != 1)
      return 10;
    if (rec_empty.commit_calls != 0)
      return 11;
  }

  return 0;
}

// ---- A04: immediate ----
int run_a04() {
  alloc_stats::reset();
  g_op_alive = 0;
  asio::io_context io;
  recorder rec;
  recording_handler h(&rec);

  // A valid external executor address that outlives the synchronous dispatch.
  executor_type io_ex = io.get_executor();

  auto* op =
      allocate_op<recording_test_op>(h, io_ex, outcome{{}, 3}, &rec);
  op->do_immediate(op, false, &io_ex);

  // With the default immediate executor the handler is queued on io.
  io.run();

  if (rec.calls != 1)
    return 1;
  if (rec.count != 3)
    return 2;
  if (rec.ec)
    return 3;
  if (rec.op_alive_at_call != 0)
    return 4;
  if (alloc_stats::allocs != alloc_stats::frees || alloc_stats::allocs == 0)
    return 5;

  // Explicit binding to another executor: the bound immediate executor is
  // used rather than the io executor.
  {
    asio::io_context other_io;
    recorder rec2;
    using bound_handler = decltype(asio::bind_immediate_executor(
        other_io.get_executor(), recording_handler(&rec2)));
    auto bound = asio::bind_immediate_executor(other_io.get_executor(),
                                               recording_handler(&rec2));

    auto* iop = allocate_op<test_op<bound_handler, executor_type>>(
        bound, io_ex, outcome{{}, 1}, &rec2);
    iop->do_immediate(iop, false, &io_ex);

    // Dispatch to the other (not running) context queues the handler there.
    if (rec2.calls != 0)
      return 6;
    other_io.run();
    if (rec2.calls != 1)
      return 7;
    if (rec2.count != 1)
      return 8;
    if (rec2.op_alive_at_call != 0)
      return 9;
  }

  return 0;
}

} // namespace

int main(int argc, char** argv) {
  if (argc != 2)
    return 2;
  const std::string_view id(argv[1]);
  if (id == "A01")
    return run_a01();
  if (id == "A02")
    return run_a02();
  if (id == "A03")
    return run_a03();
  if (id == "A04")
    return run_a04();
  return 1;
}
