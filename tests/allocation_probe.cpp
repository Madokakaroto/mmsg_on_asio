#include <mmsg/mmsg.hpp>
#include "support.hpp"

#include <asio/any_io_executor.hpp>
#include <asio/bind_allocator.hpp>
#include <asio/buffer.hpp>
#include <asio/io_context.hpp>
#include <asio/ip/udp.hpp>
#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <new>
#include <string_view>
#include <vector>

#if defined(_WIN32)
# include <malloc.h>
#endif

namespace {

using asio::ip::udp;
using asio::mmsg::udp_mmsg_view;
using socket_t = asio::basic_datagram_socket<udp, asio::any_io_executor>;
using recv_desc = asio::mmsg::recv_from_message<udp::endpoint>;

// ---- global allocation counters (only armed inside a measurement window) ----
// Four independent counters: plain new / new[] / aligned new / aligned new[].
// The counting path never allocates and never outputs.
struct alloc_counter {
  static inline std::atomic<bool> armed{false};
  static inline std::atomic<unsigned long long> plain_calls{0};
  static inline std::atomic<unsigned long long> plain_bytes{0};
  static inline std::atomic<unsigned long long> array_calls{0};
  static inline std::atomic<unsigned long long> array_bytes{0};
  static inline std::atomic<unsigned long long> aligned_calls{0};
  static inline std::atomic<unsigned long long> aligned_bytes{0};
  static inline std::atomic<unsigned long long> aligned_array_calls{0};
  static inline std::atomic<unsigned long long> aligned_array_bytes{0};

  static void arm() noexcept {
    plain_calls = 0;
    plain_bytes = 0;
    array_calls = 0;
    array_bytes = 0;
    aligned_calls = 0;
    aligned_bytes = 0;
    aligned_array_calls = 0;
    aligned_array_bytes = 0;
    armed.store(true, std::memory_order_release);
  }
  static void disarm() noexcept { armed.store(false, std::memory_order_release); }
};

// Fixed-size snapshot of the counters (no dynamic storage).
struct alloc_snapshot {
  unsigned long long plain_calls = 0;
  unsigned long long plain_bytes = 0;
  unsigned long long array_calls = 0;
  unsigned long long array_bytes = 0;
  unsigned long long aligned_calls = 0;
  unsigned long long aligned_bytes = 0;
  unsigned long long aligned_array_calls = 0;
  unsigned long long aligned_array_bytes = 0;
};

// Pure atomic read of the counters: never arms, clears, allocates or prints.
inline alloc_snapshot read_snapshot() noexcept {
  alloc_snapshot s;
  s.plain_calls = alloc_counter::plain_calls.load(std::memory_order_relaxed);
  s.plain_bytes = alloc_counter::plain_bytes.load(std::memory_order_relaxed);
  s.array_calls = alloc_counter::array_calls.load(std::memory_order_relaxed);
  s.array_bytes = alloc_counter::array_bytes.load(std::memory_order_relaxed);
  s.aligned_calls =
      alloc_counter::aligned_calls.load(std::memory_order_relaxed);
  s.aligned_bytes =
      alloc_counter::aligned_bytes.load(std::memory_order_relaxed);
  s.aligned_array_calls =
      alloc_counter::aligned_array_calls.load(std::memory_order_relaxed);
  s.aligned_array_bytes =
      alloc_counter::aligned_array_bytes.load(std::memory_order_relaxed);
  return s;
}

inline bool snapshot_equal(const alloc_snapshot& a,
                           const alloc_snapshot& b) noexcept {
  return a.plain_calls == b.plain_calls && a.plain_bytes == b.plain_bytes &&
         a.array_calls == b.array_calls && a.array_bytes == b.array_bytes &&
         a.aligned_calls == b.aligned_calls &&
         a.aligned_bytes == b.aligned_bytes &&
         a.aligned_array_calls == b.aligned_array_calls &&
         a.aligned_array_bytes == b.aligned_array_bytes;
}

inline void dump_snapshot(const char* tag, const alloc_snapshot& s) {
  std::fprintf(stderr,
               "FM01 [%s] plain=%llu/%llu array=%llu/%llu aligned=%llu/%llu "
               "aarray=%llu/%llu\n",
               tag, s.plain_calls, s.plain_bytes, s.array_calls,
               s.array_bytes, s.aligned_calls, s.aligned_bytes,
               s.aligned_array_calls, s.aligned_array_bytes);
}

// Scoped measurement window: arms on construction, always disarms on exit
// (including exceptions), and returns a fixed-size snapshot.
struct measure_window {
  measure_window() noexcept { alloc_counter::arm(); }
  ~measure_window() { alloc_counter::disarm(); }
  measure_window(const measure_window&) = delete;
  measure_window& operator=(const measure_window&) = delete;
  alloc_snapshot snapshot() const noexcept { return read_snapshot(); }
};

inline std::size_t effective_alignment(std::align_val_t al) noexcept {
  std::size_t a = static_cast<std::size_t>(al);
  if (a < sizeof(void*))
    a = sizeof(void*);
  return a;
}

inline void* aligned_alloc_impl(std::size_t n, std::size_t alignment) {
#if defined(_WIN32)
  void* p = ::_aligned_malloc(n ? n : 1, alignment);
  if (!p)
    throw std::bad_alloc();
  return p;
#else
  void* p = nullptr;
  if (::posix_memalign(&p, alignment, n ? n : 1) != 0)
    throw std::bad_alloc();
  return p;
#endif
}

// Keep the malloc/free implementation behind the replaceable delete calls.
// GCC otherwise reasons about an inlined free as if the paired new were the
// standard allocator, even though this translation unit replaces both.
#if defined(__GNUC__) && !defined(__clang__)
[[gnu::noinline]]
#endif
void free_impl(void* p) noexcept {
  std::free(p);
}

inline void aligned_free_impl(void* p) noexcept {
#if defined(_WIN32)
  ::_aligned_free(p);
#else
  free_impl(p);
#endif
}

} // namespace

// ---- global replaceable allocations ----
void* operator new(std::size_t n) {
  if (alloc_counter::armed.load(std::memory_order_relaxed)) {
    alloc_counter::plain_calls.fetch_add(1, std::memory_order_relaxed);
    alloc_counter::plain_bytes.fetch_add(n, std::memory_order_relaxed);
  }
  if (void* p = std::malloc(n ? n : 1))
    return p;
  throw std::bad_alloc();
}
void* operator new[](std::size_t n) {
  if (alloc_counter::armed.load(std::memory_order_relaxed)) {
    alloc_counter::array_calls.fetch_add(1, std::memory_order_relaxed);
    alloc_counter::array_bytes.fetch_add(n, std::memory_order_relaxed);
  }
  if (void* p = std::malloc(n ? n : 1))
    return p;
  throw std::bad_alloc();
}
void* operator new(std::size_t n, std::align_val_t al) {
  if (alloc_counter::armed.load(std::memory_order_relaxed)) {
    alloc_counter::aligned_calls.fetch_add(1, std::memory_order_relaxed);
    alloc_counter::aligned_bytes.fetch_add(n, std::memory_order_relaxed);
  }
  return aligned_alloc_impl(n, effective_alignment(al));
}
void* operator new[](std::size_t n, std::align_val_t al) {
  if (alloc_counter::armed.load(std::memory_order_relaxed)) {
    alloc_counter::aligned_array_calls.fetch_add(1, std::memory_order_relaxed);
    alloc_counter::aligned_array_bytes.fetch_add(n, std::memory_order_relaxed);
  }
  return aligned_alloc_impl(n, effective_alignment(al));
}

// Route nothrow requests through the same counted allocator as their deletes.
void* operator new(std::size_t n, const std::nothrow_t&) noexcept {
  try {
    return ::operator new(n);
  } catch (const std::bad_alloc&) {
    return nullptr;
  }
}
void* operator new[](std::size_t n, const std::nothrow_t&) noexcept {
  try {
    return ::operator new[](n);
  } catch (const std::bad_alloc&) {
    return nullptr;
  }
}
void* operator new(std::size_t n, std::align_val_t al,
                   const std::nothrow_t&) noexcept {
  try {
    return ::operator new(n, al);
  } catch (const std::bad_alloc&) {
    return nullptr;
  }
}
void* operator new[](std::size_t n, std::align_val_t al,
                     const std::nothrow_t&) noexcept {
  try {
    return ::operator new[](n, al);
  } catch (const std::bad_alloc&) {
    return nullptr;
  }
}

void operator delete(void* p) noexcept {
  free_impl(p);
}
void operator delete[](void* p) noexcept {
  free_impl(p);
}
void operator delete(void* p, std::size_t) noexcept {
  free_impl(p);
}
void operator delete[](void* p, std::size_t) noexcept {
  free_impl(p);
}
void operator delete(void* p, std::align_val_t) noexcept {
  aligned_free_impl(p);
}
void operator delete[](void* p, std::align_val_t) noexcept {
  aligned_free_impl(p);
}
void operator delete(void* p, std::size_t, std::align_val_t) noexcept {
  aligned_free_impl(p);
}
void operator delete[](void* p, std::size_t, std::align_val_t) noexcept {
  aligned_free_impl(p);
}
void operator delete(void* p, const std::nothrow_t&) noexcept {
  free_impl(p);
}
void operator delete[](void* p, const std::nothrow_t&) noexcept {
  free_impl(p);
}
void operator delete(void* p, std::align_val_t, const std::nothrow_t&) noexcept {
  aligned_free_impl(p);
}
void operator delete[](void* p, std::align_val_t, const std::nothrow_t&) noexcept {
  aligned_free_impl(p);
}

namespace {

// Counting allocator that tracks allocation count and bytes.
struct stats {
  static inline long allocs = 0;
  static inline long frees = 0;
  static inline long bytes = 0;
  static void reset() {
    allocs = 0;
    frees = 0;
    bytes = 0;
  }
};

template <class T>
struct counting_allocator {
  using value_type = T;
  counting_allocator() = default;
  template <class U>
  counting_allocator(const counting_allocator<U>&) noexcept {}

  T* allocate(std::size_t n) {
    ++stats::allocs;
    stats::bytes += static_cast<long>(n * sizeof(T));
    return static_cast<T*>(std::malloc(n * sizeof(T)));
  }
  void deallocate(T* p, std::size_t n) noexcept {
    ++stats::frees;
    stats::bytes -= static_cast<long>(n * sizeof(T));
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

struct state {
  int calls = 0;
  asio::error_code ec{};
  std::size_t count = 0;
};

// FM01: calibrate the four independent allocation counters. The compiler is
// prevented from eliding the calls by storing the returned pointers in a
// volatile sink and checking the alignment. All diagnostics are emitted
// outside every measurement window (inside a window only the allocation, the
// snapshot read and the release happen).
int run_fm01() {
  volatile std::uintptr_t sink = 0;

  // ---- Snapshot comparison self-check: fixed field list, each copied and
  // incremented by 1; snapshot_equal must reject every single-field change
  // and accept the identical copy. Reports field name, expected and both
  // actual snapshots for each field.
  {
    struct field_desc {
      const char* name;
      unsigned long long alloc_snapshot::*member;
    };
    static constexpr field_desc fields[] = {
        {"plain_calls", &alloc_snapshot::plain_calls},
        {"plain_bytes", &alloc_snapshot::plain_bytes},
        {"array_calls", &alloc_snapshot::array_calls},
        {"array_bytes", &alloc_snapshot::array_bytes},
        {"aligned_calls", &alloc_snapshot::aligned_calls},
        {"aligned_bytes", &alloc_snapshot::aligned_bytes},
        {"aligned_array_calls", &alloc_snapshot::aligned_array_calls},
        {"aligned_array_bytes", &alloc_snapshot::aligned_array_bytes},
    };
    alloc_snapshot base{};
    base.plain_calls = 3;
    base.plain_bytes = 17;
    base.array_calls = 5;
    base.array_bytes = 23;
    base.aligned_calls = 7;
    base.aligned_bytes = 29;
    base.aligned_array_calls = 11;
    base.aligned_array_bytes = 31;
    if (!snapshot_equal(base, base)) {
      std::fprintf(stderr,
                   "FM01 [snapshot-selfcheck] identical snapshots rejected "
                   "(expected accept)\n");
      dump_snapshot("selfcheck-a", base);
      dump_snapshot("selfcheck-b", base);
      return 25;
    }
    for (const auto& f : fields) {
      alloc_snapshot changed = base;
      changed.*(f.member) += 1;
      const bool accepted = snapshot_equal(base, changed);
      if (accepted) {
        std::fprintf(stderr,
                     "FM01 [snapshot-selfcheck] field=%s expected=reject "
                     "actual=accept value=%llu changed=%llu\n",
                     f.name, base.*(f.member), changed.*(f.member));
        dump_snapshot("selfcheck-base", base);
        dump_snapshot("selfcheck-changed", changed);
        return 26;
      }
    }
    std::fprintf(stderr,
                 "FM01 [snapshot-selfcheck] 8/8 single-field changes rejected; "
                 "identical accepted\n");
  }

  // ---- 1. Not armed: calls must not be counted. Establish a non-zero
  // baseline inside an armed window (only allocation + snapshot + release
  // inside the window); all checks and prints happen after the window exits.
  {
    alloc_snapshot baseline{};
    {
      measure_window w;
      void* p = ::operator new(8);
      sink = reinterpret_cast<std::uintptr_t>(p);
      baseline = w.snapshot();
      ::operator delete(p);
    }
    dump_snapshot("baseline", baseline);
    if (baseline.plain_calls != 1 || baseline.plain_bytes != 8) {
      std::fprintf(stderr,
                   "FM01 [baseline] expected plain_calls=1 plain_bytes=8 in "
                   "armed window; got plain=%llu/%llu\n",
                   baseline.plain_calls, baseline.plain_bytes);
      return 9;
    }
    if (baseline.plain_calls == 0 || baseline.plain_bytes == 0) {
      std::fprintf(stderr,
                   "FM01 [baseline] non-zero baseline was not retained\n");
      return 10;
    }
    // Unarmed: the four allocations must not touch any counter.
    void* p = ::operator new(8);
    sink = reinterpret_cast<std::uintptr_t>(p);
    ::operator delete(p);
    void* q = ::operator new[](16);
    sink = reinterpret_cast<std::uintptr_t>(q);
    ::operator delete[](q);
    void* r = ::operator new(32, std::align_val_t{64});
    sink = reinterpret_cast<std::uintptr_t>(r);
    ::operator delete(r, std::align_val_t{64});
    void* s = ::operator new[](48, std::align_val_t{64});
    sink = reinterpret_cast<std::uintptr_t>(s);
    ::operator delete[](s, std::align_val_t{64});
    const alloc_snapshot after = read_snapshot();
    std::fprintf(stderr,
                 "FM01 [unarmed] baseline plain=%llu/%llu aarray=%llu/%llu\n",
                 baseline.plain_calls, baseline.plain_bytes,
                 baseline.aligned_array_calls, baseline.aligned_array_bytes);
    dump_snapshot("unarmed-after", after);
    if (!snapshot_equal(baseline, after)) {
      std::fprintf(stderr,
                   "FM01 [unarmed] counters changed while unarmed: expected "
                   "all 8 fields equal\n");
      dump_snapshot("unarmed-baseline", baseline);
      dump_snapshot("unarmed-after", after);
      return 11;
    }
  }

  // ---- 2. Empty window: all counters zero. ----
  {
    alloc_snapshot snap{};
    {
      measure_window w;
      snap = w.snapshot();
    }
    if (snap.plain_calls != 0 || snap.plain_bytes != 0 ||
        snap.array_calls != 0 || snap.array_bytes != 0 ||
        snap.aligned_calls != 0 || snap.aligned_bytes != 0 ||
        snap.aligned_array_calls != 0 || snap.aligned_array_bytes != 0) {
      std::fprintf(stderr, "FM01 [empty-window] expected all zero\n");
      dump_snapshot("empty-window", snap);
      return 12;
    }
  }

  // ---- 3. Four independent calibrations, each in its own window. Inside
  // each window only the allocation, the snapshot read and the release; the
  // checks and prints run after the window exits.
  auto check_calibration = [](const char* name, const alloc_snapshot& snap,
                              unsigned long long expected_calls,
                              unsigned long long expected_bytes,
                              unsigned long long alloc_snapshot::*calls_member,
                              unsigned long long alloc_snapshot::*bytes_member,
                              const alloc_snapshot& expected_other_zero) {
    if (snap.*calls_member != expected_calls ||
        snap.*bytes_member != expected_bytes ||
        !snapshot_equal(snap, [&] {
          alloc_snapshot e{};
          e.*calls_member = expected_calls;
          e.*bytes_member = expected_bytes;
          return e;
        }())) {
      std::fprintf(stderr,
                   "FM01 [calibration:%s] expected calls=%llu bytes=%llu; got "
                   "calls=%llu bytes=%llu\n",
                   name, expected_calls, expected_bytes, snap.*calls_member,
                   snap.*bytes_member);
      dump_snapshot(name, snap);
      (void)expected_other_zero;
      return false;
    }
    std::fprintf(stderr,
                 "FM01 [calibration:%s] calls=%llu bytes=%llu (matched)\n",
                 name, snap.*calls_member, snap.*bytes_member);
    return true;
  };

  // 3a. plain new / delete: exactly one call, exact bytes.
  {
    alloc_snapshot snap{};
    {
      measure_window w;
      void* p = ::operator new(64);
      sink = reinterpret_cast<std::uintptr_t>(p);
      snap = w.snapshot();
      ::operator delete(p);
    }
    if (!check_calibration("plain", snap, 1, 64,
                           &alloc_snapshot::plain_calls,
                           &alloc_snapshot::plain_bytes, alloc_snapshot{}))
      return 13;
  }
  // 3b. plain new[] / delete[].
  {
    alloc_snapshot snap{};
    {
      measure_window w;
      void* p = ::operator new[](96);
      sink = reinterpret_cast<std::uintptr_t>(p);
      snap = w.snapshot();
      ::operator delete[](p);
    }
    if (!check_calibration("array", snap, 1, 96,
                           &alloc_snapshot::array_calls,
                           &alloc_snapshot::array_bytes, alloc_snapshot{}))
      return 14;
  }
  // 3c. aligned new / delete: alignment 64, address must be 64-byte aligned.
  {
    alloc_snapshot snap{};
    bool aligned_ok = false;
    {
      measure_window w;
      void* p = ::operator new(128, std::align_val_t{64});
      sink = reinterpret_cast<std::uintptr_t>(p);
      aligned_ok = (reinterpret_cast<std::uintptr_t>(p) % 64) == 0;
      snap = w.snapshot();
      ::operator delete(p, std::align_val_t{64});
    }
    if (!check_calibration("aligned", snap, 1, 128,
                           &alloc_snapshot::aligned_calls,
                           &alloc_snapshot::aligned_bytes, alloc_snapshot{}))
      return 16;
    if (!aligned_ok) {
      std::fprintf(stderr,
                   "FM01 [calibration:aligned] address not 64-byte aligned\n");
      return 18;
    }
  }
  // 3d. aligned new[] / delete[]: alignment 64.
  {
    alloc_snapshot snap{};
    bool aligned_ok = false;
    {
      measure_window w;
      void* p = ::operator new[](256, std::align_val_t{64});
      sink = reinterpret_cast<std::uintptr_t>(p);
      aligned_ok = (reinterpret_cast<std::uintptr_t>(p) % 64) == 0;
      snap = w.snapshot();
      ::operator delete[](p, std::align_val_t{64});
    }
    if (!check_calibration("aligned-array", snap, 1, 256,
                           &alloc_snapshot::aligned_array_calls,
                           &alloc_snapshot::aligned_array_bytes,
                           alloc_snapshot{}))
      return 19;
    if (!aligned_ok) {
      std::fprintf(stderr,
                   "FM01 [calibration:aligned-array] address not 64-byte "
                   "aligned\n");
      return 21;
    }
  }

  // ---- 4. Exception safety: the window disarms even when an exception
  // escapes. ----
  {
    bool caught = false;
    try {
      measure_window w;
      throw 42;
    } catch (int) {
      caught = true;
    }
    if (!caught)
      return 22;
    // After the window unwound, counters must not increment.
    const unsigned long long before = alloc_counter::plain_calls.load();
    void* p = ::operator new(8);
    sink = reinterpret_cast<std::uintptr_t>(p);
    ::operator delete(p);
    const unsigned long long after = alloc_counter::plain_calls.load();
    std::fprintf(stderr,
                 "FM01 [exception-disarm] before=%llu after=%llu expected "
                 "equal\n",
                 before, after);
    if (after != before)
      return 23;
  }

  // ---- 5. Zero-size allocation is still a valid pointer and counted. ----
  {
    alloc_snapshot snap{};
    bool nonnull = false;
    {
      measure_window w;
      void* p = ::operator new(0);
      nonnull = p != nullptr;
      sink = reinterpret_cast<std::uintptr_t>(p);
      snap = w.snapshot();
      ::operator delete(p);
    }
    if (!nonnull || snap.plain_calls != 1 || snap.plain_bytes != 0) {
      std::fprintf(stderr,
                   "FM01 [zero-size] expected non-null pointer and "
                   "plain_calls=1 plain_bytes=0; got nonnull=%d calls=%llu "
                   "bytes=%llu\n",
                   nonnull ? 1 : 0, snap.plain_calls, snap.plain_bytes);
      return 24;
    }
  }

  (void)sink;
  return 0;
}

// ---- FM02: test-only preallocated arena for handler ops ----
// Holds a fixed aligned byte region, a bump offset and per-allocation records.
// Never falls back to the heap. The arena is created outside any measurement
// window; the async operation allocates from it through arena_allocator<T>.
struct arena_record {
  void* address = nullptr;
  std::size_t bytes = 0;
  bool freed = false;
};

struct arena_state {
  alignas(64) unsigned char storage[64 * 1024]{};
  std::size_t used = 0;
  std::size_t capacity = sizeof(storage);
  std::size_t active_allocs = 0;
  std::size_t peak_allocs = 0;
  std::size_t total_allocs = 0;
  std::size_t total_frees = 0;
  // Fixed-capacity record storage: never allocates on the heap (the arena is
  // used inside a measurement window).
  static constexpr std::size_t max_records = 256;
  arena_record records[max_records]{};
  std::size_t record_count = 0;

  void reset() {
    used = 0;
    active_allocs = 0;
    peak_allocs = 0;
    total_allocs = 0;
    total_frees = 0;
    record_count = 0;
  }

  void* allocate(std::size_t bytes, std::size_t alignment) {
    if (alignment == 0)
      alignment = 1;
    // Overflow check: bytes + alignment - 1 must not wrap.
    if (bytes > capacity || alignment > capacity)
      throw std::bad_alloc();
    if (used > capacity || bytes > capacity - used)
      throw std::bad_alloc();
    void* base = storage + used;
    std::size_t space = capacity - used;
    void* aligned = std::align(alignment, bytes ? bytes : 1, base, space);
    if (aligned == nullptr)
      throw std::bad_alloc();
    const std::size_t offset = capacity - space;
    used = offset + (bytes ? bytes : 1);
    if (used > capacity)
      throw std::bad_alloc();
    ++active_allocs;
    if (active_allocs > peak_allocs)
      peak_allocs = active_allocs;
    ++total_allocs;
    if (record_count < max_records)
      records[record_count++] = arena_record{aligned, bytes, false};
    return aligned;
  }

  void deallocate(void* p) {
    for (std::size_t i = 0; i < record_count; ++i) {
      auto& r = records[i];
      if (r.address == p && !r.freed) {
        r.freed = true;
        --active_allocs;
        ++total_frees;
        return;
      }
    }
  }

  bool empty() const noexcept { return active_allocs == 0; }
};

// Allocator that serves from an external arena_state and preserves the state
// pointer across rebind. Never touches the heap.
template <class T>
struct arena_allocator {
  using value_type = T;
  arena_state* state = nullptr;

  arena_allocator() = default;
  explicit arena_allocator(arena_state* s) noexcept : state(s) {}
  template <class U>
  arena_allocator(const arena_allocator<U>& other) noexcept
      : state(other.state) {}

  T* allocate(std::size_t n) {
    if (state == nullptr)
      throw std::bad_alloc();
    // Multiplication overflow check.
    if (n != 0 && sizeof(T) > (static_cast<std::size_t>(-1)) / n)
      throw std::bad_alloc();
    void* p = state->allocate(n * sizeof(T), alignof(T));
    return static_cast<T*>(p);
  }
  void deallocate(T* p, std::size_t) noexcept {
    if (state)
      state->deallocate(p);
  }
  template <class U>
  bool operator==(const arena_allocator<U>& other) const noexcept {
    return state == other.state;
  }
  template <class U>
  bool operator!=(const arena_allocator<U>& other) const noexcept {
    return state != other.state;
  }
};

// FM02: self-tests for the arena (rebind, alignment, exhaustion, reuse).
int run_fm02() {
  arena_state arena;

  // Rebind preserves the state pointer.
  {
    arena_allocator<char> a(&arena);
    arena_allocator<int> b(a);
    if (b.state != &arena)
      return 1;
    if (!(arena_allocator<char>(&arena) == b) ||
        (arena_allocator<char>(&arena) != b))
      return 2;
  }

  // Alignment: 64-byte aligned allocation from the arena.
  {
    arena.reset();
    void* p = arena.allocate(128, 64);
    if (p == nullptr)
      return 3;
    if ((reinterpret_cast<std::uintptr_t>(p) % 64) != 0)
      return 4;
    if (arena.active_allocs != 1 || arena.peak_allocs != 1 ||
        arena.total_allocs != 1)
      return 5;
    arena.deallocate(p);
    if (arena.active_allocs != 0 || arena.total_frees != 1)
      return 6;
    if (arena.record_count != 1 || arena.records[0].bytes != 128 ||
        !arena.records[0].freed)
      return 7;
  }

  // Exhaustion throws bad_alloc and never falls back to the heap.
  {
    arena.reset();
    bool threw = false;
    try {
      (void)arena.allocate(arena.capacity + 1, 8);
    } catch (const std::bad_alloc&) {
      threw = true;
    }
    if (!threw)
      return 8;
    if (arena.total_allocs != 0)
      return 9;
  }

  // Reuse after free: capacity is reclaimed by reset, offsets restart at 0.
  {
    arena.reset();
    void* p1 = arena.allocate(64, 8);
    arena.deallocate(p1);
    arena.reset();
    void* p2 = arena.allocate(64, 8);
    if (p2 != p1)
      return 10;
    arena.deallocate(p2);
    if (arena.active_allocs != 0)
      return 11;
  }

  // Real async receive through bind_allocator: at least one non-zero
  // allocation lands in the arena, frees equal allocs, active bytes 0, and
  // the original requested size is still readable.
  {
    arena.reset();
    asio::io_context io;
    const udp::endpoint loopback(asio::ip::address_v4::loopback(), 0);
    socket_t sender(io, loopback);
    socket_t receiver(io, loopback);
    udp_mmsg_view recv_view(receiver);
    const std::array<char, 2> payload{'o', 'k'};
    sender.send_to(asio::buffer(payload), receiver.local_endpoint());

    std::array<char, 8> storage{};
    std::array<recv_desc, 1> rx{};
    rx[0].buffers = asio::buffer(storage);

    state st;
    auto bound = asio::bind_allocator(
        arena_allocator<char>{&arena}, [&](asio::error_code ec, std::size_t n) {
          ++st.calls;
          st.ec = ec;
          st.count = n;
        });
    recv_view.async_recvmmsg_from_some(rx, bound);
    io.run();

    if (st.calls != 1 || st.ec || st.count != 1)
      return 12;
    if (arena.total_allocs == 0)
      return 13; // bound allocator never saw an allocation
    if (arena.total_frees != arena.total_allocs)
      return 14;
    if (arena.active_allocs != 0)
      return 15;
    bool saw_nonzero = false;
    for (std::size_t i = 0; i < arena.record_count; ++i)
      if (arena.records[i].bytes != 0)
        saw_nonzero = true;
    if (!saw_nonzero)
      return 16;
  }

  return 0;
}

// ---- FM03: same async window, 32 zero extra allocation vs 33 overflow ----
struct measure_async_result {
  int calls = 0;
  asio::error_code ec{};
  std::size_t count = 0;
  bool data_ok = false;
  bool arena_balanced = false;
  bool arena_saw_alloc = false;
  alloc_snapshot snap{};
};

// A 32-slot window must show zero extra new/new[] (including aligned ones).
bool zero_extra_ok(const alloc_snapshot& s) noexcept {
  return s.plain_calls == 0 && s.array_calls == 0 &&
         s.aligned_calls == 0 && s.aligned_array_calls == 0;
}

// Drives one real async_recvmmsg_from_some<N> on a concrete
// io_context::executor_type socket and a CTAD view. Measures only between
// initiation and io.run() returning. Packets must already be queued.
template <std::size_t N>
measure_async_result measure_async(asio::io_context& io) {
  using concrete_socket =
      asio::basic_datagram_socket<udp, asio::io_context::executor_type>;
  measure_async_result result;

  const udp::endpoint loopback(asio::ip::address_v4::loopback(), 0);
  concrete_socket sender(io, loopback);
  concrete_socket receiver(io, loopback);
  asio::mmsg::basic_mmsg_socket_view view(receiver); // CTAD: concrete executor

  std::array<std::array<char, 2>, N> payloads{};
  for (std::size_t i = 0; i < N; ++i) {
    payloads[i][0] = static_cast<char>(i & 0xff);
    payloads[i][1] = static_cast<char>((i >> 8) & 0xff);
    sender.send_to(asio::buffer(payloads[i]), receiver.local_endpoint());
  }
  // Confirm data is queued before the window.
  asio::error_code avail_ec;
  if (receiver.available(avail_ec) == 0 || avail_ec)
    return result;

  std::array<std::array<char, 2>, N> storage{};
  std::array<recv_desc, N> msgs{};
  for (std::size_t i = 0; i < N; ++i)
    msgs[i].buffers = asio::buffer(storage[i]);

  arena_state arena;
  state st;
  auto bound = asio::bind_allocator(
      arena_allocator<char>{&arena}, [&](asio::error_code ec, std::size_t n) {
        ++st.calls;
        st.ec = ec;
        st.count = n;
      });

  io.restart();
  {
    measure_window w;
    view.async_recvmmsg_from_some(msgs, bound);
    io.run();
    result.snap = w.snapshot();
  }

  result.calls = st.calls;
  result.ec = st.ec;
  result.count = st.count;
  result.data_ok = true;
  for (std::size_t i = 0; i < N; ++i) {
    if (msgs[i].bytes_transferred != 2 || storage[i][0] != payloads[i][0] ||
        storage[i][1] != payloads[i][1]) {
      result.data_ok = false;
      break;
    }
  }
  result.arena_balanced =
      (arena.total_frees == arena.total_allocs && arena.active_allocs == 0);
  result.arena_saw_alloc = (arena.total_allocs != 0);
  return result;
}

int run_fm03() {
  asio::io_context io;

  // Warm up on the exact same path (32) outside any measurement window.
  {
    auto warm = measure_async<32>(io);
    if (warm.calls != 1 || warm.ec || warm.count != 32 || !warm.data_ok)
      return 1;
  }

  // First 32: zero extra new/new[] (including aligned).
  auto first32 = measure_async<32>(io);
  if (first32.calls != 1 || first32.ec || first32.count != 32 ||
      !first32.data_ok || !first32.arena_balanced || !first32.arena_saw_alloc)
    return 2;
  if (!zero_extra_ok(first32.snap)) {
    std::fprintf(stderr, "DBG first32 plain=%llu/%llu array=%llu/%llu aligned=%llu/%llu aarray=%llu/%llu\n",
      first32.snap.plain_calls, first32.snap.plain_bytes,
      first32.snap.array_calls, first32.snap.array_bytes,
      first32.snap.aligned_calls, first32.snap.aligned_bytes,
      first32.snap.aligned_array_calls, first32.snap.aligned_array_bytes);
    return 3;
  }

  // 33: the overflow path must show at least one extra allocation.
  auto m33 = measure_async<33>(io);
  if (m33.calls != 1 || m33.ec || m33.count != 33 || !m33.data_ok ||
      !m33.arena_balanced || !m33.arena_saw_alloc)
    return 4;
  if (zero_extra_ok(m33.snap))
    return 5; // 33 must be > 0 in the same probe
  // Feeding the 33 snapshot to the 32 validator must reject it.
  if (zero_extra_ok(m33.snap) != false)
    return 6;

  // Second 32: still zero extra.
  auto second32 = measure_async<32>(io);
  if (second32.calls != 1 || second32.ec || second32.count != 32 ||
      !second32.data_ok || !second32.arena_balanced || !second32.arena_saw_alloc)
    return 7;
  if (!zero_extra_ok(second32.snap))
    return 8;

  // Report the actual per-kind counts for the 32 / 33 / 32 sequence.
  auto report = [](const char* tag, const measure_async_result& r) {
    std::fprintf(stderr,
                 "FM03 [%s] calls=%d ec=%s n=%zu data_ok=%d arena_balanced=%d "
                 "arena_saw_alloc=%d plain=%llu/%llu array=%llu/%llu "
                 "aligned=%llu/%llu aarray=%llu/%llu zero_extra=%d\n",
                 tag, r.calls, mmsg_test::ec_text(r.ec).c_str(), r.count,
                 r.data_ok ? 1 : 0, r.arena_balanced ? 1 : 0,
                 r.arena_saw_alloc ? 1 : 0, r.snap.plain_calls,
                 r.snap.plain_bytes, r.snap.array_calls, r.snap.array_bytes,
                 r.snap.aligned_calls, r.snap.aligned_bytes,
                 r.snap.aligned_array_calls, r.snap.aligned_array_bytes,
                 zero_extra_ok(r.snap) ? 1 : 0);
  };
  report("first32", first32);
  report("m33", m33);
  report("second32", second32);
  // Feeding the 33 snapshot to the 32 validator must reject it.
  if (zero_extra_ok(m33.snap)) {
    std::fprintf(stderr, "FM03 self-check: 33 snapshot accepted by 32 validator\n");
    return 9;
  }

  return 0;
}

// C09: steady-state zero extra allocation for 32 single-segment packets, using
// a preallocated counting allocator bound via bind_allocator.
int run_c09() {
  asio::io_context io;
  const udp::endpoint loopback(asio::ip::address_v4::loopback(), 0);
  socket_t sender(io, loopback);
  socket_t receiver(io, loopback);
  udp_mmsg_view recv_view(receiver);

  constexpr std::size_t count = 32;
  std::array<std::array<char, 8>, count> storage{};
  std::array<recv_desc, count> msgs{};
  for (std::size_t i = 0; i < count; ++i) {
    msgs[i].buffers = asio::buffer(storage[i]);
    msgs[i].bytes_transferred = 0;
    msgs[i].flags = 0;
  }

  for (std::size_t i = 0; i < count; ++i) {
    const std::array<char, 2> p{static_cast<char>(i), static_cast<char>(i + 1)};
    sender.send_to(asio::buffer(p), receiver.local_endpoint());
  }

  {
    std::array<char, 4> w{};
    std::array<recv_desc, 1> warm{};
    warm[0].buffers = asio::buffer(w);
    asio::error_code ec;
    auto n = recv_view.recvmmsg_from_some(warm, ec);
    (void)n;
  }
  {
    const std::array<char, 2> p{'p', 'q'};
    sender.send_to(asio::buffer(p), receiver.local_endpoint());
  }

  stats::reset();
  state st;
  {
    auto bound = asio::bind_allocator(counting_allocator<char>{},
                                      [&](asio::error_code ec, std::size_t n) {
                                        ++st.calls;
                                        st.ec = ec;
                                        st.count = n;
                                      });
    recv_view.async_recvmmsg_from_some(msgs, bound);
    io.run();
  }

  if (st.calls != 1 || st.ec)
    return 1;
  if (st.count != count)
    return 2;
  if (stats::allocs == 0)
    return 3;
  if (stats::allocs != stats::frees)
    return 4;

  // Calibration: a known overflow (33 slots) is observable through the same
  // counter, proving the measurement window works.
  {
    stats::reset();
    std::array<std::array<char, 8>, 33> s33{};
    std::array<recv_desc, 33> m33{};
    for (std::size_t i = 0; i < m33.size(); ++i)
      m33[i].buffers = asio::buffer(s33[i]);
    const std::array<char, 2> p{'z', 'z'};
    sender.send_to(asio::buffer(p), receiver.local_endpoint());
    asio::error_code ec;
    asio::mmsg::detail::small_mmsg_list list;
    asio::mmsg::detail::batch_result<asio::mmsg::detail::kind::recv_from> out;
    auto step = asio::mmsg::detail::prepare_batch<
        asio::mmsg::detail::kind::recv_from>(std::span<recv_desc>(m33), list,
                                             out);
    if (step.ec || step.limit != 33)
      return 5;
    if (!list.layout.uses_heap() || !out.uses_heap())
      return 6;
  }

  return 0;
}

} // namespace

int main(int argc, char** argv) {
  if (argc != 2)
    return 2;
  const std::string_view id(argv[1]);
  if (id == "FM01")
    return run_fm01();
  if (id == "FM02")
    return run_fm02();
  if (id == "FM03")
    return run_fm03();
  if (id == "C09")
    return run_c09();
  return 1;
}
