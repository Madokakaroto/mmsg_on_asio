#ifndef MMSG_TESTS_SUPPORT_HPP
#define MMSG_TESTS_SUPPORT_HPP

// Shared test-only helpers reused by FL04 (T11), FJ01/FJ02/FJ04 (J06/J07),
// FQ05 (Q07), FQ02 (Q02) and R08. They live in the test tree only and are
// never included by production headers.

#include <mmsg/detail/config.hpp>

#if defined(ASIO_MMSG_BACKEND_IOCP)
# include <mmsg/detail/win_iocp/win_iocp_mmsg_op.hpp>
#elif defined(ASIO_MMSG_BACKEND_REACTIVE)
# include <mmsg/detail/reactive/reactive_mmsg_op.hpp>
#endif

#include <cstddef>
#include <cstdlib>
#include <mutex>
#include <new>
#include <string>
#include <type_traits>
#include <typeinfo>
#include <vector>

namespace mmsg_test {

// Test-side type trait: true only for the current backend's real mmsg op
// template (win_iocp_mmsg_op<...> on IOCP, reactive_mmsg_op<...> on epoll).
// Every other allocated type (scheduler state, strand nodes, handlers, ...)
// is recorded as a non-target event.
template <class T>
struct is_mmsg_op : std::false_type {};

#if defined(ASIO_MMSG_BACKEND_IOCP)
template <asio::mmsg::detail::kind K, class M, class Handler, class E>
struct is_mmsg_op<asio::mmsg::detail::win_iocp_mmsg_op<K, M, Handler, E>>
    : std::true_type {};
#elif defined(ASIO_MMSG_BACKEND_REACTIVE)
template <asio::mmsg::detail::kind K, class M, class Handler, class E>
struct is_mmsg_op<asio::mmsg::detail::reactive_mmsg_op<K, M, Handler, E>>
    : std::true_type {};
#endif

// One allocation event. `freed` flips when the matching deallocate arrives.
// `target` is true only when the rebound allocator's value_type is the real
// backend op; `type_name` carries the typeid name for diagnostics.
struct allocation_event {
  std::size_t seq = 0;
  void* address = nullptr;
  std::size_t bytes = 0;
  bool freed = false;
  bool target = false;
  const char* type_name = "";
};

// External allocation log shared by all copies of tracking_allocator<T>.
// Events are appended under a mutex because strand dispatch may allocate from
// a different thread than the initiating one. Address reuse is distinguished
// by the independent sequence number: release() frees the earliest unfreed
// event at that address, never a later reallocation at the same address.
struct allocation_log {
  std::vector<allocation_event> events;
  std::size_t next_seq = 1;
  int alive = 0;
  mutable std::mutex mutex;

  std::size_t record(void* p, std::size_t bytes, bool target = false,
                     const char* type_name = "") {
    std::lock_guard<std::mutex> lock(mutex);
    const std::size_t seq = next_seq++;
    events.push_back(
        allocation_event{seq, p, bytes, false, target, type_name});
    ++alive;
    return seq;
  }

  void release(void* p) {
    std::lock_guard<std::mutex> lock(mutex);
    for (auto& e : events) {
      if (e.address == p && !e.freed) {
        e.freed = true;
        --alive;
        return;
      }
    }
  }

  // True when the event with the given sequence number has been freed.
  bool is_freed(std::size_t seq) const {
    std::lock_guard<std::mutex> lock(mutex);
    for (const auto& e : events)
      if (e.seq == seq)
        return e.freed;
    return false;
  }

  // Sequence numbers of events recorded at or after `from`.
  std::vector<std::size_t> seqs_from(std::size_t from) const {
    std::lock_guard<std::mutex> lock(mutex);
    std::vector<std::size_t> out;
    for (const auto& e : events)
      if (e.seq >= from)
        out.push_back(e.seq);
    return out;
  }

  // Copies all events under the mutex for read-only inspection.
  std::vector<allocation_event> snapshot_events() const {
    std::lock_guard<std::mutex> lock(mutex);
    return events;
  }

  // Sequence numbers of target-op events recorded at or after `from`.
  std::vector<std::size_t> target_seqs_from(std::size_t from) const {
    std::lock_guard<std::mutex> lock(mutex);
    std::vector<std::size_t> out;
    for (const auto& e : events)
      if (e.seq >= from && e.target)
        out.push_back(e.seq);
    return out;
  }

  // Locks exactly one target op allocated at or after `from`. Returns false
  // when there is none or more than one (ambiguity is a failure).
  bool unique_target_since(std::size_t from, std::size_t& seq_out) const {
    const auto seqs = target_seqs_from(from);
    if (seqs.size() != 1)
      return false;
    seq_out = seqs[0];
    return true;
  }

  std::size_t next_seq_number() const {
    std::lock_guard<std::mutex> lock(mutex);
    return next_seq;
  }

  // True when every recorded allocation has been freed and none is alive.
  bool balanced() const {
    std::lock_guard<std::mutex> lock(mutex);
    if (alive != 0)
      return false;
    for (const auto& e : events)
      if (!e.freed)
        return false;
    return true;
  }
};

// Allocator that records every allocation/deallocation into an external log.
// All copies (across rebinds) share the same log pointer. The value_type is
// written into each event so target op allocations can be told apart from
// scheduler/strand allocations.
template <class T>
struct tracking_allocator {
  using value_type = T;
  allocation_log* log = nullptr;

  tracking_allocator() = default;
  explicit tracking_allocator(allocation_log* l) : log(l) {}
  template <class U>
  tracking_allocator(const tracking_allocator<U>& other) noexcept
      : log(other.log) {}

  T* allocate(std::size_t n) {
    void* p = std::malloc(n * sizeof(T));
    if (!p)
      throw std::bad_alloc();
    if (log)
      log->record(p, n * sizeof(T), is_mmsg_op<T>::value, typeid(T).name());
    return static_cast<T*>(p);
  }

  void deallocate(T* p, std::size_t) noexcept {
    if (log)
      log->release(p);
    std::free(p);
  }

  template <class U>
  bool operator==(const tracking_allocator<U>& other) const noexcept {
    return log == other.log;
  }
  template <class U>
  bool operator!=(const tracking_allocator<U>& other) const noexcept {
    return log != other.log;
  }
};

// Validator self-check (FL04): synthetic logs must reject bad samples and
// must not confuse a reallocated address with the earlier freed event.
inline bool allocation_log_self_check() {
  // 1. Empty log: no target event can be locked.
  {
    allocation_log log;
    std::size_t seq = 0;
    if (log.unique_target_since(1, seq))
      return false;
    if (log.balanced() != true)
      return false;
  }
  // 2. Only scheduling (non-target) allocations: still no target op.
  {
    allocation_log log;
    const std::size_t from = log.next_seq_number();
    int dummy = 0;
    (void)log.record(&dummy, sizeof(void*), false, "scheduler");
    std::size_t seq = 0;
    if (log.unique_target_since(from, seq))
      return false;
    // An all-non-target log is balanced only after its event is freed.
    if (log.balanced())
      return false;
    log.release(&dummy);
    if (!log.balanced())
      return false;
  }
  // 3. Target still active must be rejected by balanced() and is_freed().
  {
    allocation_log log;
    const std::size_t from = log.next_seq_number();
    int dummy = 0;
    const std::size_t seq =
        log.record(&dummy, 64, true, "win_iocp_mmsg_op|reactive_mmsg_op");
    std::size_t found = 0;
    if (!log.unique_target_since(from, found) || found != seq)
      return false;
    if (log.balanced())
      return false;
    if (log.is_freed(seq))
      return false;
    log.release(&dummy);
    if (!log.balanced() || !log.is_freed(seq))
      return false;
  }
  // 4. Same address freed then reallocated: sequence numbers stay distinct
  //    and freeing the second allocation must not flip the first one back.
  {
    allocation_log log;
    int dummy = 0;
    const std::size_t first = log.record(&dummy, 32, true, "op");
    log.release(&dummy);
    const std::size_t second = log.record(&dummy, 32, true, "op");
    if (first == second)
      return false;
    if (!log.is_freed(first) || log.is_freed(second) || log.balanced())
      return false;
    log.release(&dummy);
    if (!log.is_freed(second) || !log.balanced())
      return false;
  }
  // 5. Two target allocations at once: ambiguous, unique lock must fail.
  {
    allocation_log log;
    const std::size_t from = log.next_seq_number();
    int a = 0, b = 0;
    (void)log.record(&a, 8, true, "op");
    (void)log.record(&b, 8, true, "op");
    std::size_t seq = 0;
    if (log.unique_target_since(from, seq))
      return false;
    log.release(&a);
    log.release(&b);
  }
  return true;
}

// Formats an error_code as "category:value" for failure diagnostics.
template <class EC>
inline std::string ec_text(const EC& ec) {
  if (!ec)
    return "ok";
  return std::string(ec.category().name()) + ":" + std::to_string(ec.value());
}

} // namespace mmsg_test

#endif
