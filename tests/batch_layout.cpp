#include <mmsg/detail/batch_result.hpp>
#include <mmsg/detail/message_traits.hpp>
#include <mmsg/detail/mmsg_ops.hpp>
#include <mmsg/detail/small_mmsg_list.hpp>
#include "support.hpp"
#include <asio/buffer.hpp>
#include <asio/ip/tcp.hpp>
#include <asio/ip/udp.hpp>
#include <array>
#include <cstdint>
#include <cstdio>
#include <deque>
#include <limits>
#include <span>
#include <string>
#include <string_view>
#include <type_traits>
#include <vector>

namespace {

using asio::ip::udp;
using namespace asio::mmsg;
using namespace asio::mmsg::detail;

template <typename T>
concept has_message_traits = requires { message_traits<T>::operation; };

// FI02: buffer proxies that only convert implicitly to Asio buffers; they
// expose no data()/size(). The traits accept them, so both passes must use
// the same conversion.
struct const_proxy {
  asio::const_buffer b;
  operator asio::const_buffer() const noexcept { return b; }
};
struct mutable_proxy {
  asio::mutable_buffer b;
  operator asio::mutable_buffer() const noexcept { return b; }
};
static_assert(asio::is_const_buffer_sequence<std::array<const_proxy, 2>>::value);
static_assert(asio::is_mutable_buffer_sequence<std::array<mutable_proxy, 2>>::value);

// FI02-R3A: read-only range checker for one slot's native buffers. It works on
// plain values only (never forms a pointer), so self-check samples can exercise
// every rejection path without constructing an out-of-range pointer. Callers
// must not call first(i)[j] unless validate_slot_range returns an empty
// string.
struct slot_range_query {
  const char* scenario = "";
  std::size_t slot_index = 0;
  std::size_t expected_offset = 0;
  std::size_t expected_segments = 0;
  std::size_t layout_size = 0;
  std::size_t buffers_size = 0;
  std::size_t offset = 0;
  std::size_t segments = 0;
  bool check_segment = false;
  std::size_t segment_index = 0;
};

inline std::string validate_slot_range(const EC& step_ec,
                                       std::size_t step_limit,
                                       const slot_range_query& q) {
  if (step_ec)
    return std::string(q.scenario) + ": prepare_batch error " +
           mmsg_test::ec_text(step_ec);
  if (q.slot_index >= step_limit)
    return std::string(q.scenario) + ": slot " +
           std::to_string(q.slot_index) + " >= step.limit " +
           std::to_string(step_limit);
  if (q.slot_index >= q.layout_size)
    return std::string(q.scenario) + ": slot " +
           std::to_string(q.slot_index) + " >= layout.size() " +
           std::to_string(q.layout_size);
  if (q.offset != q.expected_offset)
    return std::string(q.scenario) + ": slot " +
           std::to_string(q.slot_index) + " offset " +
           std::to_string(q.offset) + " != expected " +
           std::to_string(q.expected_offset);
  if (q.segments != q.expected_segments)
    return std::string(q.scenario) + ": slot " +
           std::to_string(q.slot_index) + " segments " +
           std::to_string(q.segments) + " != expected " +
           std::to_string(q.expected_segments);
  if (q.offset > q.buffers_size)
    return std::string(q.scenario) + ": slot " +
           std::to_string(q.slot_index) + " offset " +
           std::to_string(q.offset) + " > buffers.size() " +
           std::to_string(q.buffers_size);
  if (q.segments > q.buffers_size - q.offset)
    return std::string(q.scenario) + ": slot " +
           std::to_string(q.slot_index) + " segments " +
           std::to_string(q.segments) + " > remaining " +
           std::to_string(q.buffers_size - q.offset);
  if (q.check_segment && q.segment_index >= q.segments)
    return std::string(q.scenario) + ": slot " +
           std::to_string(q.slot_index) + " segment " +
           std::to_string(q.segment_index) + " >= segments " +
           std::to_string(q.segments);
  return {};
}

// Validates the slot at `slot_index` (expected offset/segments) and, when
// `check_segment` is set, the segment index; fills `q` from the real layout
// only after the slot index is proven in range.
inline std::string validate_slot_from_list(const EC& step_ec,
                                           std::size_t step_limit,
                                           const char* scenario,
                                           const small_mmsg_list& list,
                                           std::size_t slot_index,
                                           std::size_t expected_offset,
                                           std::size_t expected_segments,
                                           bool check_segment,
                                           std::size_t segment_index,
                                           slot_range_query* out_query = nullptr) {
  slot_range_query q;
  q.scenario = scenario;
  q.slot_index = slot_index;
  q.expected_offset = expected_offset;
  q.expected_segments = expected_segments;
  q.layout_size = list.layout.size();
  q.buffers_size = list.buffers.size();
  q.check_segment = check_segment;
  q.segment_index = segment_index;
  if (slot_index < list.layout.size()) {
    q.offset = list.layout[slot_index].offset;
    q.segments = list.layout[slot_index].segments;
  }
  if (out_query)
    *out_query = q;
  return validate_slot_range(step_ec, step_limit, q);
}

// FI02-R5A: single-slot receive preflight. Returns one of "prepare-error",
// "wrong-limit", "wrong-buffer-count" or "ok" (in that order). Only
// !ec && limit == 1 && buffers_size == 1 is accepted; the generic
// validate_slot_range stays a range check (remaining capacity may exceed the
// segment count) because multi-slot groups still rely on it.
inline const char* d10_recv_preflight(const EC& ec, std::size_t limit,
                                      std::size_t buffers_size) noexcept {
  if (ec)
    return "prepare-error";
  if (limit != 1)
    return "wrong-limit";
  if (buffers_size != 1)
    return "wrong-buffer-count";
  return "ok";
}

inline const void* native_buffer_address(const native_buffer& b) noexcept {
#if defined(ASIO_MMSG_BACKEND_IOCP)
  return b.buf;
#else
  return b.iov_base;
#endif
}

inline std::size_t native_buffer_length(const native_buffer& b) noexcept {
#if defined(ASIO_MMSG_BACKEND_IOCP)
  return b.len;
#else
  return b.iov_len;
#endif
}

// D01: traits for the four descriptor types.
static_assert(has_message_traits<send_to_message<udp::endpoint>>);
static_assert(has_message_traits<recv_from_message<udp::endpoint>>);
static_assert(has_message_traits<send_message<>>);
static_assert(has_message_traits<recv_message<>>);

static_assert(message_traits<send_to_message<udp::endpoint>>::operation ==
              kind::send_to);
static_assert(std::is_same_v<
              message_traits<send_to_message<udp::endpoint>>::endpoint_type,
              udp::endpoint>);
static_assert(std::is_same_v<
              message_traits<send_to_message<udp::endpoint>>::buffers_type,
              asio::const_buffer>);

static_assert(message_traits<recv_from_message<udp::endpoint>>::operation ==
              kind::recv_from);
static_assert(std::is_same_v<
              message_traits<recv_from_message<udp::endpoint>>::endpoint_type,
              udp::endpoint>);
static_assert(std::is_same_v<
              message_traits<recv_from_message<udp::endpoint>>::buffers_type,
              asio::mutable_buffer>);

static_assert(message_traits<send_message<>>::operation == kind::send);
static_assert(std::is_same_v<message_traits<send_message<>>::endpoint_type,
                             void>);
static_assert(std::is_same_v<message_traits<send_message<>>::buffers_type,
                             asio::const_buffer>);

static_assert(message_traits<recv_message<>>::operation == kind::recv);
static_assert(std::is_same_v<message_traits<recv_message<>>::endpoint_type,
                             void>);
static_assert(std::is_same_v<message_traits<recv_message<>>::buffers_type,
                             asio::mutable_buffer>);

// A plain integer has no matching specialization.
static_assert(!has_message_traits<int>);
static_assert(!has_message_traits<void>);

// D02: message_range accepts writable contiguous borrowed ranges of the
// matching descriptor kind.
using send_to_desc = send_to_message<udp::endpoint>;
using recv_from_desc = recv_from_message<udp::endpoint>;
using send_desc = send_message<>;
using recv_desc = recv_message<>;
using tcp_endpoint = asio::ip::tcp::endpoint;

static_assert(message_range<kind::send_to, udp, std::array<send_to_desc, 2>&>);
static_assert(message_range<kind::send_to, udp, std::vector<send_to_desc>&>);
static_assert(message_range<kind::send_to, udp, std::span<send_to_desc>>);
static_assert(message_range<kind::send_to, udp, const std::span<send_to_desc>>);
static_assert(message_range<kind::recv_from, udp, std::array<recv_from_desc, 2>&>);
static_assert(message_range<kind::recv_from, udp, std::vector<recv_from_desc>&>);
static_assert(message_range<kind::recv_from, udp, std::span<recv_from_desc>>);
static_assert(message_range<kind::send, udp, std::array<send_desc, 2>&>);
static_assert(message_range<kind::recv, udp, std::array<recv_desc, 2>&>);

// Const elements, temporaries and non-contiguous ranges are rejected.
static_assert(!message_range<kind::send_to, udp, const std::array<send_to_desc, 2>&>);
static_assert(!message_range<kind::send_to, udp, std::array<send_to_desc, 2>>);
static_assert(!message_range<kind::send_to, udp, std::vector<send_to_desc>>);
static_assert(!message_range<kind::send_to, udp, std::deque<send_to_desc>&>);
static_assert(!message_range<kind::send_to, udp, std::span<const send_to_desc>>);
static_assert(!message_range<kind::recv_from, udp, std::span<const recv_from_desc>>);

// Non-descriptors and mismatched kinds/endpoints are rejected.
static_assert(!message_range<kind::send_to, udp, std::array<int, 2>&>);
static_assert(!message_range<kind::send_to, udp, std::array<send_desc, 2>&>);
static_assert(!message_range<kind::send_to, udp, std::array<recv_from_desc, 2>&>);
static_assert(!message_range<kind::send_to, udp, std::array<send_to_message<tcp_endpoint>, 2>&>);
static_assert(!message_range<kind::recv_from, udp, std::array<recv_from_message<tcp_endpoint>, 2>&>);

// Read-only receive buffers and volatile elements are rejected.
static_assert(!message_range<kind::recv_from, udp,
              std::array<recv_from_message<udp::endpoint, asio::const_buffer>, 2>&>);
static_assert(!message_range<kind::recv, udp,
              std::array<recv_message<asio::const_buffer>, 2>&>);
static_assert(!message_range<kind::send_to, udp, std::array<volatile send_to_desc, 2>&>);

int run_d01() {
  // All checks are compile-time; reaching here means they held.
  return 0;
}

int run_d02() {
  // All checks are compile-time; reaching here means they held.
  return 0;
}

// D03: to_span returns a span over the original storage without copying.
int run_d03() {
  std::array<send_to_desc, 3> arr{};
  auto s = to_span<kind::send_to, udp>(arr);
  static_assert(std::is_same_v<decltype(s), std::span<send_to_desc>>);
  if (s.data() != arr.data() || s.size() != arr.size())
    return 1;
  s[1].bytes_transferred = 42;
  if (arr[1].bytes_transferred != 42)
    return 2;

  std::vector<recv_from_desc> vec(4);
  auto sv = to_span<kind::recv_from, udp>(vec);
  if (sv.data() != vec.data() || sv.size() != 4)
    return 3;
  sv[3].bytes_transferred = 7;
  if (vec[3].bytes_transferred != 7)
    return 4;

  // A temporary borrowable span is accepted.
  std::array<send_to_desc, 2> backing{};
  auto s2 = to_span<kind::send_to, udp>(
      std::span<send_to_desc>(backing));
  if (s2.data() != backing.data() || s2.size() != 2)
    return 5;

  // Empty range: no dereference, size zero.
  std::vector<recv_from_desc> empty;
  auto se = to_span<kind::recv_from, udp>(empty);
  if (se.size() != 0)
    return 6;

  // Const span of non-const elements is still accepted (elements are writable).
  auto sc = to_span<kind::send_to, udp>(std::span<send_to_desc>(backing));
  if (sc.size() != 2)
    return 7;

  return 0;
}

// D04: outcome/plan_step, preflight ordering and finish_prefix.
int run_d04() {
  using asio::error::invalid_argument;
  using asio::error::bad_descriptor;
  using asio::error::would_block;
  using asio::error::try_again;

  constexpr auto high_bit = std::uint64_t{1} << 32;
  constexpr auto negative_high_bit = -std::int64_t{4294967296};
  static_assert(normalize_flags(0) == 0);
  static_assert(normalize_flags(0ULL) == 0);
  static_assert(normalize_flags(false) == 0);
  static_assert(normalize_flags(1) == 1);
  static_assert(normalize_flags(-1) == 1);
  static_assert(normalize_flags(true) == 1);
  static_assert(normalize_flags(high_bit) == 1);
  static_assert(normalize_flags(negative_high_bit) == 1);
  static_assert(normalize_flags(UINT64_MAX) == 1);
  static_assert(!flag_arg<double>);
  static_assert(!flag_arg<asio::error_code>);
  const auto check_empty_closed = [](const char* scenario, auto flags,
                                     const asio::error_code& expected) {
    const auto p = preflight(normalize_flags(flags), 0, false);
    if (p.ec == expected && p.limit == 0)
      return true;
    std::fprintf(stderr, "D04 [%s, empty and closed] expected (%s, 0), "
                         "got (%s, %zu)\n",
                 scenario, mmsg_test::ec_text(expected).c_str(),
                 mmsg_test::ec_text(p.ec).c_str(), p.limit);
    return false;
  };
  if (!check_empty_closed("0", 0, {}) ||
      !check_empty_closed("0ULL", 0ULL, {}) ||
      !check_empty_closed("false", false, {}) ||
      !check_empty_closed("1", 1, invalid_argument) ||
      !check_empty_closed("-1", -1, invalid_argument) ||
      !check_empty_closed("true", true, invalid_argument) ||
      !check_empty_closed("2^32", high_bit, invalid_argument) ||
      !check_empty_closed("-2^32", negative_high_bit, invalid_argument) ||
      !check_empty_closed("UINT64_MAX", UINT64_MAX, invalid_argument))
    return 14;

  // Order: non-zero flags -> invalid_argument,0 (even if empty and closed).
  {
    auto p = preflight(asio::socket_base::message_flags(1), 0, false);
    if (p.ec != invalid_argument || p.limit != 0)
      return 1;
  }
  {
    auto p = preflight(asio::socket_base::message_flags(1), 16, true);
    if (p.ec != invalid_argument || p.limit != 0)
      return 2;
  }
  // Empty -> {},0 (even if closed).
  {
    auto p = preflight(0, 0, false);
    if (p.ec || p.limit != 0)
      return 3;
    p = preflight(0, 0, true);
    if (p.ec || p.limit != 0)
      return 4;
  }
  // Closed -> bad_descriptor,0.
  {
    auto p = preflight(0, 8, false);
    if (p.ec != bad_descriptor || p.limit != 0)
      return 5;
  }
  // Open non-empty -> {}, min(size, 1024).
  {
    auto p = preflight(0, 1, true);
    if (p.ec || p.limit != 1)
      return 6;
    p = preflight(0, 1024, true);
    if (p.ec || p.limit != 1024)
      return 7;
    p = preflight(0, 1025, true);
    if (p.ec || p.limit != 1024)
      return 8;
  }

  // finish_prefix keeps the error only when nothing completed.
  {
    auto o = finish_prefix(1, would_block);
    if (o.ec || o.count != 1)
      return 9;
    o = finish_prefix(0, would_block);
    if (o.ec != would_block || o.count != 0)
      return 10;
    o = finish_prefix(3, asio::error::invalid_argument);
    if (o.ec || o.count != 3)
      return 11;
  }

  // is_blocked recognizes would_block and try_again only.
  if (!is_blocked(would_block) || !is_blocked(try_again))
    return 12;
  if (is_blocked(asio::error_code()) || is_blocked(bad_descriptor))
    return 13;

  return 0;
}

bool expect_reset(bool ok, const char* scenario) {
  if (!ok)
    std::fprintf(stderr, "%s expected reset success, got allocation failure\n",
                 scenario);
  return ok;
}

// D05: small_array inline storage, heap fallback and non-copyable/movable.
int run_d05() {
  using arr = small_array<int, 32>;
  static_assert(!std::is_copy_constructible_v<arr>);
  static_assert(!std::is_copy_assignable_v<arr>);
  static_assert(!std::is_move_constructible_v<arr>);
  static_assert(!std::is_move_assignable_v<arr>);

  arr a;
  if (a.size() != 0 || a.uses_heap())
    return 1;

  if (!expect_reset(a.reset(32), "D05 [32 items]") ||
      a.size() != 32 || a.uses_heap())
    return 2;
  a[0] = 11;
  a[31] = 22;
  if (a[0] != 11 || a[31] != 22 || a.data() != &a[0])
    return 3;

  if (!expect_reset(a.reset(33), "D05 [33 items]") ||
      a.size() != 33 || !a.uses_heap())
    return 4;
  a[0] = 33;
  a[32] = 44;
  if (a[0] != 33 || a[32] != 44 || a.data() != &a[0])
    return 5;

  const auto* heap = a.data();
  const bool oversized = a.reset((std::numeric_limits<std::size_t>::max)());
  const bool intact = a.size() == 33 && a.data() == heap &&
                      a[0] == 33 && a[32] == 44;
  if (oversized || !intact) {
    std::fprintf(stderr, "D05 [oversized reset] expected success=0 intact=1, "
                         "got success=%d intact=%d size=%zu\n",
                 oversized, intact, a.size());
    return 9;
  }

  // Shrinking back to inline releases the heap allocation.
  if (!expect_reset(a.reset(32), "D05 [shrink to inline]") ||
      a.size() != 32 || a.uses_heap())
    return 6;

  if (!expect_reset(a.reset(0), "D05 [empty]") ||
      a.size() != 0 || a.uses_heap())
    return 7;

  // Const access.
  if (!expect_reset(a.reset(2), "D05 [const access]"))
    return 8;
  a[1] = 9;
  const arr& ca = a;
  if (ca[1] != 9 || ca.data()[1] != 9 || ca.size() != 2)
    return 8;

  return 0;
}

// D06: slot_result/batch_result staging and commit.
int run_d06() {
  using desc = recv_from_message<udp::endpoint>;
  const udp::endpoint src(asio::ip::address_v4::loopback(), 1234);
  const udp::endpoint sentinel_ep(asio::ip::address_v4::loopback(), 9999);

  std::array<desc, 2> msgs{};
  msgs[0].bytes_transferred = 100;
  msgs[0].flags = 55;
  msgs[0].source = sentinel_ep;
  msgs[1].bytes_transferred = 100;
  msgs[1].flags = 55;
  msgs[1].source = sentinel_ep;

  // An uncommitted result must not touch the descriptors, even when destroyed.
  {
    batch_result<kind::recv_from> staged;
    if (!expect_reset(staged.reset(2), "D06 [uncommitted receive]"))
      return 7;
    staged[0].bytes = 7;
    staged[0].flags = 1;
    staged[0].set_source(src);
    staged[1].bytes = 8;
    if (msgs[0].bytes_transferred != 100 || msgs[0].flags != 55 ||
        msgs[0].source != sentinel_ep)
      return 1;
    if (msgs[1].bytes_transferred != 100 || msgs[1].flags != 55 ||
        msgs[1].source != sentinel_ep)
      return 2;
  }
  if (msgs[0].bytes_transferred != 100 || msgs[0].flags != 55 ||
      msgs[0].source != sentinel_ep)
    return 3;

  // Committing only the first item clears its old flags, writes the new
  // source and leaves the second item's three fields as sentinels.
  batch_result<kind::recv_from> staged;
  if (!expect_reset(staged.reset(2), "D06 [receive prefix]"))
    return 8;
  staged[0].bytes = 7;
  staged[0].flags = 0;
  staged[0].set_source(src);
  staged[1].bytes = 8;
  staged[1].flags = 3;
  staged[1].set_source(udp::endpoint{});
  staged.commit(std::span<desc>(msgs), 1);

  if (msgs[0].bytes_transferred != 7 || msgs[0].flags != 0 ||
      msgs[0].source != src)
    return 4;
  if (msgs[1].bytes_transferred != 100 || msgs[1].flags != 55 ||
      msgs[1].source != sentinel_ep)
    return 5;

  // Send slots carry only the byte count.
  using send_desc_t = send_to_message<udp::endpoint>;
  std::array<send_desc_t, 2> sends{};
  sends[0].bytes_transferred = 100;
  sends[1].bytes_transferred = 100;
  batch_result<kind::send_to> send_staged;
  if (!expect_reset(send_staged.reset(2), "D06 [send]"))
    return 9;
  send_staged[0].bytes = 3;
  send_staged[1].bytes = 4;
  send_staged.commit(std::span<send_desc_t>(sends), 2);
  if (sends[0].bytes_transferred != 3 || sends[1].bytes_transferred != 4)
    return 6;

  return 0;
}

// D07: small_mmsg_list two-dimensional inline/heap thresholds and checked_add.
int run_d07() {
  // checked_add rejects wraparound and leaves total unchanged on failure.
  {
    std::size_t total = 10;
    if (!checked_add(total, 5) || total != 15)
      return 1;
    const std::size_t limit = std::numeric_limits<std::size_t>::max();
    std::size_t almost = limit - 1;
    if (checked_add(almost, 2) || almost != limit - 1)
      return 2;
    if (!checked_add(almost, 1) || almost != limit)
      return 3;
    if (checked_add(almost, 1))
      return 4;
  }

  small_mmsg_list list;

  // Slot dimension: 32 inline, 33 heap.
  if (!expect_reset(list.reset_slots(32), "D07 [32 slots]") ||
      list.layout.size() != 32 || list.layout.uses_heap())
    return 5;
  if (!expect_reset(list.reset_slots(33), "D07 [33 slots]") ||
      list.layout.size() != 33 || !list.layout.uses_heap())
    return 6;

  // Segment dimension is independent: 64 inline, 65 heap.
  if (!expect_reset(list.reset_buffers(64), "D07 [64 buffers]") ||
      list.buffers.size() != 64 || list.buffers.uses_heap())
    return 7;
  if (!expect_reset(list.reset_buffers(65), "D07 [65 buffers]") ||
      list.buffers.size() != 65 || !list.buffers.uses_heap())
    return 8;

  // first(i) addresses follow the recorded offsets.
  if (!expect_reset(list.reset_slots(3), "D07 [offset check slots]") ||
      !expect_reset(list.reset_buffers(6), "D07 [offset check buffers]"))
    return 9;
  list.layout[0] = {0, 1, 1};
  list.layout[1] = {1, 3, 3};
  list.layout[2] = {4, 2, 2};
  if (list.first(0) != list.buffers.data() + 0)
    return 9;
  if (list.first(1) != list.buffers.data() + 1)
    return 10;
  if (list.first(2) != list.buffers.data() + 4)
    return 11;

  // Writing through first() reaches the underlying buffer array.
#if defined(ASIO_MMSG_BACKEND_IOCP)
  list.first(1)[2].len = 77;
  if (list.buffers[3].len != 77)
    return 12;
#else
  list.first(1)[2].iov_len = 77;
  if (list.buffers[3].iov_len != 77)
    return 12;
#endif

  return 0;
}

// D08: segment_limit and measure.
int run_d08() {
  if (segment_limit() == 0)
    return 1;

  std::array<char, 16> buf{};
  slot_layout slot{};

  // Three segments, including a zero-length one, keep their order and capacity.
  {
    std::array<asio::const_buffer, 3> bufs{
        asio::const_buffer(buf.data(), 4),
        asio::const_buffer(buf.data() + 4, 0),
        asio::const_buffer(buf.data() + 4, 8)};
    send_to_message<udp::endpoint, std::array<asio::const_buffer, 3>> msg{
        bufs, {}};
    auto ec = measure<kind::send_to>(msg, 8, slot);
    if (ec || slot.segments != 3 || slot.capacity != 12 || slot.offset != 0)
      return 2;
  }

  // An empty sequence is normalized to one zero-length segment.
  {
    std::array<asio::const_buffer, 0> bufs{};
    send_to_message<udp::endpoint, std::array<asio::const_buffer, 0>> msg{
        bufs, {}};
    auto ec = measure<kind::send_to>(msg, 8, slot);
    if (ec || slot.segments != 1 || slot.capacity != 0)
      return 3;
  }

  // Exceeding the per-descriptor test limit is rejected.
  {
    std::array<asio::const_buffer, 3> bufs{
        asio::const_buffer(buf.data(), 4),
        asio::const_buffer(buf.data() + 4, 4),
        asio::const_buffer(buf.data() + 8, 4)};
    send_to_message<udp::endpoint, std::array<asio::const_buffer, 3>> msg{
        bufs, {}};
    auto ec = measure<kind::send_to>(msg, 2, slot);
    if (ec != asio::error::invalid_argument)
      return 4;
  }

  // A zero limit rejects even an empty normalized sequence.
  {
    std::array<asio::const_buffer, 0> bufs{};
    send_to_message<udp::endpoint, std::array<asio::const_buffer, 0>> msg{
        bufs, {}};
    auto ec = measure<kind::send_to>(msg, 0, slot);
    if (ec != asio::error::invalid_argument)
      return 5;
  }

  // Capacity matches exactly.
  {
    std::array<asio::const_buffer, 2> bufs{
        asio::const_buffer(buf.data(), 5),
        asio::const_buffer(buf.data() + 8, 7)};
    send_to_message<udp::endpoint, std::array<asio::const_buffer, 2>> msg{
        bufs, {}};
    auto ec = measure<kind::send_to>(msg, 2, slot);
    if (ec || slot.segments != 2 || slot.capacity != 12)
      return 6;
  }

  // Proxy elements (implicit conversion only) measure 2+3 = 5 capacity.
  {
    std::array<const_proxy, 2> bufs{
        const_proxy{asio::const_buffer(buf.data(), 2)},
        const_proxy{asio::const_buffer(buf.data() + 2, 3)}};
    send_to_message<udp::endpoint, std::array<const_proxy, 2>> msg{bufs, {}};
    auto ec = measure<kind::send_to>(msg, 8, slot);
    std::fprintf(stderr,
                 "D08 [proxy] segments=%zu capacity=%zu ec=%s expected=(2,5,ok)\n",
                 slot.segments, slot.capacity, mmsg_test::ec_text(ec).c_str());
    if (ec || slot.segments != 2 || slot.capacity != 5)
      return 7;
  }

  // 96-segment layout: 32 descriptors x 3 segments, segment #65 (index 64) is
  // the second segment of descriptor 21 (list.first(21)[1]) with length 2 and
  // address storage.data() + 64. Report the real segment/capacity values and
  // verify the index-64 address and length without ever reading out of bounds.
  {
    // The last buffer (index 95) starts at storage+95 with length 3, so the
    // backing storage needs 98 bytes.
    std::array<char, 32 * 3 + 2> storage{};
    using vec = std::vector<asio::const_buffer>;
    using desc = send_to_message<udp::endpoint, vec>;
    std::array<desc, 32> msgs{};
    for (std::size_t i = 0; i < msgs.size(); ++i) {
      msgs[i].buffers = {asio::const_buffer(storage.data() + i * 3 + 0, 1),
                         asio::const_buffer(storage.data() + i * 3 + 1, 2),
                         asio::const_buffer(storage.data() + i * 3 + 2, 3)};
    }
    small_mmsg_list list;
    batch_result<kind::send_to> out;
    auto step = prepare_batch<kind::send_to>(std::span<desc>(msgs), list, out);
    const std::size_t seg_count = list.buffers.size();
    const bool heap = list.buffers.uses_heap();
    std::fprintf(stderr,
                 "D08 [96-seg] limit=%zu ec=%s segments=%zu heap=%d\n",
                 step.limit, mmsg_test::ec_text(step.ec).c_str(), seg_count,
                 heap ? 1 : 0);
    if (step.ec || step.limit != 32 || seg_count != 96 || !heap) {
      std::fprintf(stderr,
                   "D08 [96-seg] rejected: expected limit=32 segments=96 "
                   "heap=1; got limit=%zu segments=%zu heap=%d\n",
                   step.limit, seg_count, heap ? 1 : 0);
      return 20;
    }
    // Segment #65 is index 64: list.first(21)[1] (descriptor 21, segment 1).
    // Validate the slot range and the segment index before touching any
    // native buffer; the diagnostic only reports safely obtained fields.
    slot_range_query q65;
    const std::string err65 = validate_slot_from_list(
        step.ec, step.limit, "D08 [96-seg:#65]", list, 21, 63, 3, true, 1,
        &q65);
    if (!err65.empty()) {
      std::fprintf(stderr,
                   "D08 [96-seg:#65] range rejected: %s (layout_size=%zu "
                   "buffers_size=%zu)\n",
                   err65.c_str(), q65.layout_size, q65.buffers_size);
      return 21;
    }
    std::fprintf(stderr,
                 "D08 [96-seg] list_layout_65=(segments=%zu offset=%zu "
                 "capacity=%zu)\n",
                 list.layout[21].segments, list.layout[21].offset,
                 list.layout[21].capacity);
    const std::size_t slot21_off = list.layout[21].offset;
    const native_buffer* b64 = list.first(21);
    const void* addr64 = native_buffer_address(b64[1]);
    const std::size_t len64 = native_buffer_length(b64[1]);
    const bool addr_ok = (addr64 == static_cast<const void*>(storage.data() + 64));
    const bool len_ok = (len64 == 2);
    std::fprintf(stderr,
                 "D08 [96-seg] #65=index64 slot21_offset=%zu addr=%p "
                 "expected=%p addr_ok=%d len=%zu expected=2 len_ok=%d\n",
                 slot21_off, addr64,
                 static_cast<const void*>(storage.data() + 64),
                 addr_ok ? 1 : 0, len64, len_ok ? 1 : 0);
    if (!addr_ok || !len_ok)
      return 22;
  }

  return 0;
}

// D09: layout_prefix stops at the first invalid descriptor.
int run_d09() {
  std::array<char, 16> buf{};
  small_mmsg_list list;

  // Limit 2 with descriptors [1, 3, 1] segments: only the first is valid.
  {
    using vec = std::vector<asio::const_buffer>;
    using desc = send_to_message<udp::endpoint, vec>;
    std::array<desc, 3> msgs{};
    msgs[0].buffers = {asio::const_buffer(buf.data(), 1)};
    msgs[1].buffers = {asio::const_buffer(buf.data(), 1),
                       asio::const_buffer(buf.data() + 1, 1),
                       asio::const_buffer(buf.data() + 2, 1)};
    msgs[2].buffers = {asio::const_buffer(buf.data(), 1)};

    auto step = layout_prefix<kind::send_to>(std::span<desc>(msgs), list, 2);
    if (step.ec || step.limit != 1)
      return 1;
    if (list.layout.size() != 3)
      return 2;
    if (list.layout[0].segments != 1 || list.layout[0].offset != 0)
      return 3;
    if (list.buffers.size() != 1)
      return 4;
  }

  // If the first descriptor is invalid the whole step fails with the error.
  {
    using vec = std::vector<asio::const_buffer>;
    using desc = send_to_message<udp::endpoint, vec>;
    std::array<desc, 2> msgs{};
    msgs[0].buffers = {asio::const_buffer(buf.data(), 1),
                       asio::const_buffer(buf.data() + 1, 1),
                       asio::const_buffer(buf.data() + 2, 1)};
    msgs[1].buffers = {asio::const_buffer(buf.data(), 1)};
    auto step = layout_prefix<kind::send_to>(std::span<desc>(msgs), list, 2);
    if (step.ec != asio::error::invalid_argument || step.limit != 0)
      return 5;
  }

  return 0;
}

// D10: fill_buffers/prepare_batch across the 96-segment and 32/33-slot edges.
int run_d10() {
  using vec = std::vector<asio::const_buffer>;
  using desc = send_to_message<udp::endpoint, vec>;

  // FI02-R3A self-check: pure-value samples through the same
  // validate_slot_range used by the real checks. No pointer is constructed.
  {
    struct sample {
      const char* name;
      bool expect_accept;
      const char* expect_substr;
      slot_range_query q;
      std::size_t step_limit = 32;
    };
    auto make = [](std::size_t slot, std::size_t exp_off,
                   std::size_t exp_segs, std::size_t layout_size,
                   std::size_t buffers_size, std::size_t off,
                   std::size_t segs, bool check_seg, std::size_t seg_idx) {
      slot_range_query q;
      q.scenario = "selfcheck";
      q.slot_index = slot;
      q.expected_offset = exp_off;
      q.expected_segments = exp_segs;
      q.layout_size = layout_size;
      q.buffers_size = buffers_size;
      q.offset = off;
      q.segments = segs;
      q.check_segment = check_seg;
      q.segment_index = seg_idx;
      return q;
    };
    const sample samples[] = {
        // Fewer slots in the layout (31 instead of 32): slot 31 is rejected.
        {"fewer-slots-layout", false, ">= layout.size()",
         make(31, 93, 3, 31, 96, 0, 0, false, 0)},
        // Fewer slots allowed by step.limit: layout has 33 entries but only
        // 32 were prepared, so slot 32 must be rejected by the limit check.
        {"fewer-slots-limit", false, ">= step.limit",
         make(32, 96, 0, 33, 96, 96, 0, false, 0)},
        // Offset beyond the buffer array.
        {"offset-out-of-bounds", false, "> buffers.size()",
         make(0, 97, 1, 32, 96, 97, 1, false, 0)},
        // Offset in range but the remaining buffers cannot hold the segments.
        {"remaining-insufficient", false, "> remaining",
         make(31, 95, 3, 32, 96, 95, 3, false, 0)},
        // Segment index equal to the segment count.
        {"segment-out-of-range", false, ">= segments",
         make(21, 63, 3, 32, 96, 63, 3, true, 3)},
        // Legal (63, 3) slot with segment index 1.
        {"legal-63-3", true, "",
         make(21, 63, 3, 32, 96, 63, 3, true, 1)},
        // FI02-R4A: single-slot layouts (limit = layout = buffers = 1,
        // offset 0, segments 1, segment 0) are legal; each single-field
        // change is rejected while the other expected values stay fixed.
        {"single-slot-legal", true, "",
         make(0, 0, 1, 1, 1, 0, 1, true, 0), 1},
        {"single-slot-missing-layout", false, ">= layout.size()",
         make(0, 0, 1, 0, 1, 0, 1, true, 0), 1},
        {"single-slot-offset-1", false, "offset 1 != expected 0",
         make(0, 0, 1, 1, 1, 1, 1, true, 0), 1},
        {"single-slot-segments-0", false, "segments 0 != expected 1",
         make(0, 0, 1, 1, 1, 0, 0, true, 0), 1},
        {"single-slot-buffers-0", false, "> remaining 0",
         make(0, 0, 1, 1, 0, 0, 1, true, 0), 1},
        {"single-slot-segment-1", false, ">= segments",
         make(0, 0, 1, 1, 1, 0, 1, true, 1), 1},
    };
    int pass = 0;
    int total = 0;
    for (const auto& sm : samples) {
      ++total;
      const std::string err =
          validate_slot_range(EC{}, sm.step_limit, sm.q);
      const bool accepted = err.empty();
      const bool ok = (accepted == sm.expect_accept) &&
                      (sm.expect_accept || err.find(sm.expect_substr) !=
                                               std::string::npos);
      std::fprintf(stderr,
                   "D10 [selfcheck] sample=%s slot=%zu offset=%zu segments=%zu "
                   "buffers_size=%zu expected=%s actual=%s reason='%s' "
                   "result=%s\n",
                   sm.name, sm.q.slot_index, sm.q.offset, sm.q.segments,
                   sm.q.buffers_size,
                   sm.expect_accept ? "accept" : "reject",
                   accepted ? "accept" : "reject", err.c_str(),
                   ok ? "match" : "MISMATCH");
      if (ok)
        ++pass;
    }
    // FI02-R5A: single-slot receive preflight samples. (ok, 1, 1) is accepted;
    // changing only ec, limit, or buffer count (0 or 2) hits the named reason.
    // buffers_size=2 would pass the old range check (offset 0 + 1 segment <= 2),
    // so it is a distinct "one extra item" sample, not an offset error.
    struct preflight_sample {
      const char* name;
      bool ec_set;
      std::size_t limit;
      std::size_t buffers_size;
      const char* expect_reason;
      bool expect_accept;
    };
    const preflight_sample preflight_samples[] = {
        {"recv-preflight-legal", false, 1, 1, "ok", true},
        {"recv-preflight-prepare-error", true, 1, 1, "prepare-error", false},
        {"recv-preflight-wrong-limit", false, 2, 1, "wrong-limit", false},
        {"recv-preflight-buffers-0", false, 1, 0, "wrong-buffer-count", false},
        {"recv-preflight-buffers-2", false, 1, 2, "wrong-buffer-count", false},
    };
    for (const auto& ps : preflight_samples) {
      ++total;
      const EC ec = ps.ec_set ? EC(asio::error::invalid_argument) : EC{};
      const char* reason = d10_recv_preflight(ec, ps.limit, ps.buffers_size);
      const bool accepted = (std::string_view(reason) == "ok");
      const bool ok = (accepted == ps.expect_accept) &&
                      (std::string_view(reason) == ps.expect_reason);
      std::fprintf(stderr,
                   "D10 [selfcheck] sample=%s ec=%s limit=%zu buffers_size=%zu "
                   "expected=(reason=%s verdict=%s) actual=(reason=%s "
                   "verdict=%s) result=%s\n",
                   ps.name,
                   ps.ec_set ? mmsg_test::ec_text(ec).c_str() : "ok", ps.limit,
                   ps.buffers_size, ps.expect_reason,
                   ps.expect_accept ? "accept" : "reject", reason,
                   accepted ? "accept" : "reject",
                   ok ? "match" : "MISMATCH");
      if (ok)
        ++pass;
    }
    std::fprintf(stderr, "D10 [selfcheck] summary: %d/%d matched\n", pass,
                 total);
    if (pass != total)
      return 30;
  }

  // 32 descriptors x 3 segments = 96 native buffers, each with exact address
  // and length. The last buffer (index 95) has length 3 at storage+95, so the
  // backing storage needs 98 bytes.
  {
    std::array<char, 32 * 3 + 2> storage{};
    std::array<desc, 32> msgs{};
    for (std::size_t i = 0; i < msgs.size(); ++i) {
      msgs[i].buffers = {
          asio::const_buffer(storage.data() + i * 3 + 0, 1),
          asio::const_buffer(storage.data() + i * 3 + 1, 2),
          asio::const_buffer(storage.data() + i * 3 + 2, 3)};
    }

    small_mmsg_list list;
    batch_result<kind::send_to> out;
    auto step = prepare_batch<kind::send_to>(std::span<desc>(msgs), list, out);
    if (step.ec || step.limit != 32)
      return 1;
    if (list.buffers.size() != 96)
      return 2;
    if (!list.buffers.uses_heap())
      return 3;

    std::size_t checked_segments = 0;
    std::size_t first_bad = static_cast<std::size_t>(-1);
    for (std::size_t i = 0; i < 32; ++i) {
      // Validate the slot range and each segment index before touching the
      // native buffer array.
      slot_range_query q;
      const std::string slot_err = validate_slot_from_list(
          step.ec, step.limit, "D10 [96-seg]", list, i, 3 * i, 3, false, 0,
          &q);
      if (!slot_err.empty()) {
        std::fprintf(stderr,
                     "D10 [96-seg] range rejected before access: %s "
                     "(layout_size=%zu buffers_size=%zu)\n",
                     slot_err.c_str(), q.layout_size, q.buffers_size);
        return 4;
      }
      const native_buffer* b = list.first(i);
      for (std::size_t j = 0; j < 3; ++j) {
        slot_range_query sq = q;
        sq.check_segment = true;
        sq.segment_index = j;
        const std::string seg_err =
            validate_slot_range(step.ec, step.limit, sq);
        if (!seg_err.empty()) {
          std::fprintf(stderr,
                       "D10 [96-seg] segment range rejected before access: "
                       "%s\n",
                       seg_err.c_str());
          return 4;
        }
        ++checked_segments;
        const void* got_addr = native_buffer_address(b[j]);
        const std::size_t got_len = native_buffer_length(b[j]);
        if (got_addr != storage.data() + i * 3 + j || got_len != j + 1) {
          if (first_bad == static_cast<std::size_t>(-1))
            first_bad = i * 3 + j;
        }
      }
      // The last segment is writable through the original storage.
      storage[i * 3 + 2] = static_cast<char>(i);
    }
    // #65 (index 64) is list.first(21)[1].
    slot_range_query q64;
    const std::string err64 = validate_slot_from_list(
        step.ec, step.limit, "D10 [96-seg:#65]", list, 21, 63, 3, true, 1,
        &q64);
    if (!err64.empty()) {
      std::fprintf(stderr,
                   "D10 [96-seg:#65] range rejected: %s (layout_size=%zu "
                   "buffers_size=%zu)\n",
                   err64.c_str(), q64.layout_size, q64.buffers_size);
      return 5;
    }
    const native_buffer* b64 = list.first(21);
    const void* addr64 = native_buffer_address(b64[1]);
    const std::size_t len64 = native_buffer_length(b64[1]);
    const bool first_bad_none = (first_bad == static_cast<std::size_t>(-1));
    const std::ptrdiff_t first_bad_out =
        first_bad_none ? static_cast<std::ptrdiff_t>(-1)
                       : static_cast<std::ptrdiff_t>(first_bad);
    std::fprintf(stderr,
                 "D10 [96-seg] segments=%zu checked=%zu first_bad=%td #65="
                 "addr_ok=%d len=%zu heap=%d\n",
                 list.buffers.size(), checked_segments, first_bad_out,
                 addr64 == static_cast<const void*>(storage.data() + 64) ? 1 : 0,
                 len64, list.buffers.uses_heap() ? 1 : 0);
    if (!first_bad_none) {
      const native_buffer* bb = list.first(first_bad / 3);
      const std::size_t bj = first_bad % 3;
      const std::size_t expected_len = first_bad % 3 + 1;
      std::fprintf(stderr,
                   "D10 [96-seg] segment mismatch at index %zu: actual "
                   "addr=%p len=%zu; expected addr=%p len=%zu\n",
                   first_bad, native_buffer_address(bb[bj]),
                   native_buffer_length(bb[bj]),
                   static_cast<const void*>(storage.data() + first_bad),
                   expected_len);
      return 4;
    }
    if (addr64 != static_cast<const void*>(storage.data() + 64) ||
        len64 != 2)
      return 5;
  }

  // 32 x 2 = 64 segments stays inline (no heap spill).
  {
    std::array<char, 64> storage{};
    std::array<desc, 32> msgs{};
    for (std::size_t i = 0; i < msgs.size(); ++i) {
      msgs[i].buffers = {
          asio::const_buffer(storage.data() + i * 2, 1),
          asio::const_buffer(storage.data() + i * 2 + 1, 1)};
    }
    small_mmsg_list list;
    batch_result<kind::send_to> out;
    auto step = prepare_batch<kind::send_to>(std::span<desc>(msgs), list, out);
    if (step.ec || step.limit != 32)
      return 6;
    if (list.buffers.size() != 64 || list.buffers.uses_heap())
      return 7;
  }

  // 33 x 1 = 33 segments: only the slot dimension spills to the heap.
  {
    std::array<char, 33> storage{};
    std::array<desc, 33> msgs{};
    for (std::size_t i = 0; i < msgs.size(); ++i)
      msgs[i].buffers = {asio::const_buffer(storage.data() + i, 1)};
    small_mmsg_list list;
    batch_result<kind::send_to> out;
    auto step = prepare_batch<kind::send_to>(std::span<desc>(msgs), list, out);
    if (step.ec || step.limit != 33)
      return 8;
    if (list.layout.size() != 33 || !list.layout.uses_heap())
      return 9;
    if (list.buffers.size() != 33 || list.buffers.uses_heap())
      return 10;
  }

  // Recv direction fills writable buffers and keeps an empty sequence as a
  // zero-length placeholder without reading it. Both groups validate the slot
  // layout (slot 0, offset 0, 1 segment, segment 0) through the same
  // validate_slot_from_list before taking list.first(0)[0] once.
  {
    using mvec = std::vector<asio::mutable_buffer>;
    using rdesc = recv_from_message<udp::endpoint, mvec>;
    std::array<char, 4> storage{};
    std::array<rdesc, 1> msgs{};
    msgs[0].buffers = {asio::mutable_buffer(storage.data(), 4)};
    small_mmsg_list list;
    batch_result<kind::recv_from> out;
    auto step = prepare_batch<kind::recv_from>(std::span<rdesc>(msgs), list, out);
    // FI02-R5A: cache the real values and require exactly one native buffer
    // before any range check or pointer access.
    const EC step_ec = step.ec;
    const std::size_t step_limit = step.limit;
    const std::size_t buffers_size = list.buffers.size();
    const char* preflight =
        d10_recv_preflight(step_ec, step_limit, buffers_size);
    if (std::string_view(preflight) != "ok") {
      std::fprintf(stderr,
                   "D10 [recv-single] preflight rejected: reason=%s "
                   "expected=(ec=ok limit=1 buffers_size=1) actual=(ec=%s "
                   "limit=%zu buffers_size=%zu)\n",
                   preflight, mmsg_test::ec_text(step_ec).c_str(), step_limit,
                   buffers_size);
      return 11;
    }
    slot_range_query q;
    const std::string range_err = validate_slot_from_list(
        step.ec, step.limit, "D10 [recv-single]", list, 0, 0, 1, true, 0, &q);
    if (!range_err.empty()) {
      std::fprintf(stderr,
                   "D10 [recv-single] range rejected: %s (limit=%zu offset=%zu "
                   "segments=%zu layout_size=%zu buffers_size=%zu)\n",
                   range_err.c_str(), step.limit, q.offset, q.segments,
                   q.layout_size, q.buffers_size);
      return 12;
    }
    const native_buffer* b = list.first(0);
    const void* addr = native_buffer_address(b[0]);
    const std::size_t len = native_buffer_length(b[0]);
    const bool addr_ok = (addr == storage.data());
    std::fprintf(stderr,
                 "D10 [recv-single] layout=(limit=%zu offset=%zu segments=%zu) "
                 "buffers_size=%zu addr_ok=%d len=%zu expected=(1,0,1) "
                 "buffers_size=1 addr_ok=1 len=4\n",
                 step.limit, q.offset, q.segments, buffers_size,
                 addr_ok ? 1 : 0, len);
    if (!addr_ok || len != 4)
      return 12;
  }
  {
    using mvec = std::vector<asio::mutable_buffer>;
    using rdesc = recv_from_message<udp::endpoint, mvec>;
    std::array<rdesc, 1> msgs{};
    msgs[0].buffers = {};
    small_mmsg_list list;
    batch_result<kind::recv_from> out;
    auto step = prepare_batch<kind::recv_from>(std::span<rdesc>(msgs), list, out);
    // FI02-R5A: same single-slot preflight before validate_slot_from_list and
    // before taking the placeholder pointer.
    const EC step_ec = step.ec;
    const std::size_t step_limit = step.limit;
    const std::size_t buffers_size = list.buffers.size();
    const char* preflight =
        d10_recv_preflight(step_ec, step_limit, buffers_size);
    if (std::string_view(preflight) != "ok") {
      std::fprintf(stderr,
                   "D10 [recv-empty] preflight rejected: reason=%s "
                   "expected=(ec=ok limit=1 buffers_size=1) actual=(ec=%s "
                   "limit=%zu buffers_size=%zu)\n",
                   preflight, mmsg_test::ec_text(step_ec).c_str(), step_limit,
                   buffers_size);
      return 14;
    }
    slot_range_query q;
    const std::string range_err = validate_slot_from_list(
        step.ec, step.limit, "D10 [recv-empty]", list, 0, 0, 1, true, 0, &q);
    if (!range_err.empty()) {
      std::fprintf(stderr,
                   "D10 [recv-empty] range rejected: %s (limit=%zu offset=%zu "
                   "segments=%zu layout_size=%zu buffers_size=%zu)\n",
                   range_err.c_str(), step.limit, q.offset, q.segments,
                   q.layout_size, q.buffers_size);
      return 15;
    }
    const native_buffer* b = list.first(0);
    const std::size_t len = native_buffer_length(b[0]);
    std::fprintf(stderr,
                 "D10 [recv-empty] layout=(limit=%zu offset=%zu segments=%zu) "
                 "buffers_size=%zu len=%zu expected=(1,0,1) buffers_size=1 "
                 "len=0\n",
                 step.limit, q.offset, q.segments, buffers_size, len);
    if (len != 0)
      return 15;
  }

  // Proxy elements: send and recv both fill native pointers and lengths.
  {
    std::array<char, 8> storage{};
    std::array<const_proxy, 2> sbufs{
        const_proxy{asio::const_buffer(storage.data() + 0, 2)},
        const_proxy{asio::const_buffer(storage.data() + 2, 3)}};
    using sdesc = send_to_message<udp::endpoint, std::array<const_proxy, 2>>;
    std::array<sdesc, 1> semsgs{};
    semsgs[0].buffers = sbufs;
    small_mmsg_list slist;
    batch_result<kind::send_to> sout;
    auto sstep = prepare_batch<kind::send_to>(std::span<sdesc>(semsgs), slist,
                                              sout);
    if (sstep.ec || sstep.limit != 1)
      return 16;
    slot_range_query sq;
    const std::string srange = validate_slot_from_list(
        sstep.ec, sstep.limit, "D10 [proxy-send]", slist, 0, 0, 2, false, 0,
        &sq);
    if (!srange.empty()) {
      std::fprintf(stderr,
                   "D10 [proxy-send] range rejected: %s (layout_size=%zu "
                   "buffers_size=%zu)\n",
                   srange.c_str(), sq.layout_size, sq.buffers_size);
      return 17;
    }
    const native_buffer* sb = slist.first(0);
    const void* s0_addr = native_buffer_address(sb[0]);
    const std::size_t s0_len = native_buffer_length(sb[0]);
    const void* s1_addr = native_buffer_address(sb[1]);
    const std::size_t s1_len = native_buffer_length(sb[1]);
    std::fprintf(stderr,
                 "D10 [proxy-send] limit=%zu segments=%zu "
                 "seg0=(addr_ok=%d len=%zu) seg1=(addr_ok=%d len=%zu)\n",
                 sstep.limit, slist.buffers.size(),
                 s0_addr == static_cast<const void*>(storage.data() + 0) ? 1 : 0,
                 s0_len,
                 s1_addr == static_cast<const void*>(storage.data() + 2) ? 1 : 0,
                 s1_len);
    if (s0_addr != static_cast<const void*>(storage.data() + 0) ||
        s0_len != 2 || s1_addr != static_cast<const void*>(storage.data() + 2) ||
        s1_len != 3)
      return 17;

    std::array<char, 8> rstorage{};
    std::array<mutable_proxy, 2> rbufs{
        mutable_proxy{asio::mutable_buffer(rstorage.data() + 0, 2)},
        mutable_proxy{asio::mutable_buffer(rstorage.data() + 2, 3)}};
    using rdesc = recv_from_message<udp::endpoint, std::array<mutable_proxy, 2>>;
    std::array<rdesc, 1> remsgs{};
    remsgs[0].buffers = rbufs;
    small_mmsg_list rlist;
    batch_result<kind::recv_from> rout;
    auto rstep = prepare_batch<kind::recv_from>(std::span<rdesc>(remsgs), rlist,
                                                rout);
    if (rstep.ec || rstep.limit != 1)
      return 18;
    slot_range_query rq;
    const std::string rrange = validate_slot_from_list(
        rstep.ec, rstep.limit, "D10 [proxy-recv]", rlist, 0, 0, 2, false, 0,
        &rq);
    if (!rrange.empty()) {
      std::fprintf(stderr,
                   "D10 [proxy-recv] range rejected: %s (layout_size=%zu "
                   "buffers_size=%zu)\n",
                   rrange.c_str(), rq.layout_size, rq.buffers_size);
      return 19;
    }
    const native_buffer* rb = rlist.first(0);
    const void* r0_addr = native_buffer_address(rb[0]);
    const std::size_t r0_len = native_buffer_length(rb[0]);
    const void* r1_addr = native_buffer_address(rb[1]);
    const std::size_t r1_len = native_buffer_length(rb[1]);
    std::fprintf(stderr,
                 "D10 [proxy-recv] limit=%zu segments=%zu "
                 "seg0=(addr_ok=%d len=%zu) seg1=(addr_ok=%d len=%zu)\n",
                 rstep.limit, rlist.buffers.size(),
                 r0_addr == static_cast<const void*>(rstorage.data() + 0) ? 1 : 0,
                 r0_len,
                 r1_addr == static_cast<const void*>(rstorage.data() + 2) ? 1 : 0,
                 r1_len);
    if (r0_addr != static_cast<const void*>(rstorage.data() + 0) ||
        r0_len != 2 || r1_addr != static_cast<const void*>(rstorage.data() + 2) ||
        r1_len != 3)
      return 19;
  }

  return 0;
}

} // namespace

int main(int argc, char** argv) {
  if (argc != 2)
    return 2;
  const std::string_view id(argv[1]);
  if (id == "D01")
    return run_d01();
  if (id == "D02")
    return run_d02();
  if (id == "D03")
    return run_d03();
  if (id == "D04")
    return run_d04();
  if (id == "D05")
    return run_d05();
  if (id == "D06")
    return run_d06();
  if (id == "D07")
    return run_d07();
  if (id == "D08")
    return run_d08();
  if (id == "D09")
    return run_d09();
  if (id == "D10")
    return run_d10();
  return 1;
}
