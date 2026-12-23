// Copyright (c) 2026-12-20 180185184@qq.com
// SPDX-License-Identifier: BSL-1.0

#ifndef ASIO_MMSG_DETAIL_MMSG_OPS_HPP
#define ASIO_MMSG_DETAIL_MMSG_OPS_HPP

#include <mmsg/detail/batch_result.hpp>
#include <mmsg/detail/message_traits.hpp>
#include <mmsg/detail/small_mmsg_list.hpp>
#include <mmsg/detail/socket_service_bridge.hpp>
#include <asio/buffer.hpp>
#include <asio/detail/socket_ops.hpp>
#include <cstddef>
#include <cstring>
#include <limits>
#include <span>
#include <utility>

#if defined(ASIO_MMSG_BACKEND_REACTIVE)
# include <sys/socket.h>
# include <unistd.h>
#endif

namespace asio::mmsg::detail {

// Adds n to total, rejecting wraparound. On failure total is unchanged.
inline bool checked_add(std::size_t& total, std::size_t n) noexcept {
  if (n > (std::numeric_limits<std::size_t>::max)() - total)
    return false;
  total += n;
  return true;
}

// Maximum number of segments the platform accepts in one datagram.
inline std::size_t segment_limit() noexcept {
#if defined(ASIO_MMSG_BACKEND_IOCP)
  return static_cast<std::size_t>((std::numeric_limits<DWORD>::max)());
#else
# if defined(IOV_MAX)
  constexpr std::size_t system_limit = IOV_MAX;
# else
  static const long cached = ::sysconf(_SC_IOV_MAX);
  const std::size_t system_limit =
      cached > 0 ? static_cast<std::size_t>(cached) : 0;
# endif
  using iovlen_type = decltype(::msghdr::msg_iovlen);
  constexpr auto field_limit = (std::numeric_limits<iovlen_type>::max)();
  return std::cmp_less(field_limit, system_limit)
             ? static_cast<std::size_t>(field_limit)
             : system_limit;
#endif
}

// Computes the segment count and capacity of one descriptor using Asio's
// buffer sequence iterators. Empty sequences are normalized to one zero-length
// segment. max_segments limits how many segments a single descriptor may use.
template <kind K, class M>
EC measure(const M& msg, std::size_t max_segments, slot_layout& slot) noexcept {
  using buffers_type = typename message_traits<M>::buffers_type;
  slot.offset = 0;
  slot.segments = 0;
  slot.capacity = 0;

  if (max_segments == 0)
    return asio::error::invalid_argument;

  const buffers_type& buffers = msg.buffers;
  auto it = asio::buffer_sequence_begin(buffers);
  const auto end = asio::buffer_sequence_end(buffers);

  for (; it != end; ++it) {
    // Convert through the Asio buffer type so proxy elements (implicit
    // conversion only) are accepted exactly as the is_buffer_sequence trait
    // allows.
    using buffer_type = std::conditional_t<is_receive_v<K>, asio::mutable_buffer,
                                           asio::const_buffer>;
    const buffer_type b = *it;
    if (slot.segments >= max_segments)
      return asio::error::invalid_argument;
    const std::size_t len = static_cast<std::size_t>(b.size());
#if defined(ASIO_MMSG_BACKEND_IOCP)
    if (len > static_cast<std::size_t>((std::numeric_limits<ULONG>::max)()))
      return asio::error::invalid_argument;
    if (!checked_add(slot.capacity, len))
      return asio::error::invalid_argument;
    if (slot.capacity >
        static_cast<std::size_t>((std::numeric_limits<DWORD>::max)()))
      return asio::error::invalid_argument;
#else
    if (!checked_add(slot.capacity, len))
      return asio::error::invalid_argument;
#endif
    ++slot.segments;
  }

  if (slot.segments == 0) {
    if (max_segments < 1)
      return asio::error::invalid_argument;
    slot.segments = 1;
    slot.capacity = 0;
  }

  return {};
}

// Measures the valid prefix of the batch. Slots are reset first, then each
// descriptor is measured in order and its integer offset recorded. Stops at the
// first invalid descriptor: if it is the first item the whole step fails,
// otherwise the buffers array is allocated once for the valid prefix.
template <kind K, class M>
plan_step layout_prefix(std::span<M> msgs, small_mmsg_list& list,
                        std::size_t max_segments) noexcept {
  if (!list.reset_slots(msgs.size()))
    return {asio::error::no_memory, 0};
  if (msgs.empty())
    return {{}, 0};

  std::size_t total_segments = 0;
  std::size_t valid = 0;
  for (std::size_t i = 0; i < msgs.size(); ++i) {
    slot_layout slot{};
    EC ec = measure<K>(msgs[i], max_segments, slot);
    if (ec) {
      if (i == 0)
        return {ec, 0};
      break;
    }
    if (!checked_add(total_segments, slot.segments)) {
      if (i == 0)
        return {asio::error::invalid_argument, 0};
      break;
    }
    slot.offset = total_segments - slot.segments;
    list.layout[i] = slot;
    ++valid;
  }

  if (!list.reset_buffers(total_segments))
    return {asio::error::no_memory, 0};
  return {{}, valid};
}

// Valid zero-length placeholder address used for empty buffer sequences.
// It is never dereferenced.
inline char* placeholder_pointer() noexcept {
  static char placeholder = 0;
  return &placeholder;
}

// Second pass: fills the native buffers for one descriptor from its buffer
// sequence. Sends drop the const only at the system ABI boundary; receives
// require originally writable storage.
template <kind K, class M>
void fill_buffers(const M& msg, native_buffer* dst) noexcept {
  using buffers_type = typename message_traits<M>::buffers_type;
  const buffers_type& buffers = msg.buffers;
  auto it = asio::buffer_sequence_begin(buffers);
  const auto end = asio::buffer_sequence_end(buffers);

  std::size_t i = 0;
  for (; it != end; ++it, ++i) {
    using buffer_type = std::conditional_t<is_receive_v<K>, asio::mutable_buffer,
                                           asio::const_buffer>;
    const buffer_type b = *it;
#if defined(ASIO_MMSG_BACKEND_IOCP)
    if constexpr (is_receive_v<K>)
      dst[i].buf = static_cast<char*>(b.data());
    else
      dst[i].buf = const_cast<char*>(static_cast<const char*>(b.data()));
    dst[i].len = static_cast<ULONG>(b.size());
#else
    if constexpr (is_receive_v<K>)
      dst[i].iov_base = static_cast<void*>(b.data());
    else
      dst[i].iov_base =
          const_cast<void*>(static_cast<const void*>(b.data()));
    dst[i].iov_len = b.size();
#endif
  }

  if (i == 0) {
#if defined(ASIO_MMSG_BACKEND_IOCP)
    dst[0].buf = placeholder_pointer();
    dst[0].len = 0;
#else
    dst[0].iov_base = placeholder_pointer();
    dst[0].iov_len = 0;
#endif
  }
}

// Allocates and fills the native arrays for the valid prefix. Allocation
// failure is reported as no_memory so it cannot escape a reactor perform().
template <kind K, class M>
plan_step prepare_batch(std::span<M> msgs, small_mmsg_list& list,
                        batch_result<K>& out) noexcept {
  plan_step step = layout_prefix<K>(msgs, list, segment_limit());
  if (step.ec || step.limit == 0)
    return step;

  if (!out.reset(step.limit))
    return {asio::error::no_memory, 0};

  for (std::size_t i = 0; i < step.limit; ++i)
    fill_buffers<K>(msgs[i], list.first(i));

  return step;
}

#if defined(ASIO_MMSG_BACKEND_IOCP)
// Maps a raw Winsock error value to Asio's error space.
inline EC win_error(int raw) noexcept {
  if (raw == WSAEWOULDBLOCK)
    return asio::error::would_block;
  if (raw == ERROR_PORT_UNREACHABLE)
    return asio::error::connection_refused;
  // Match Asio's non-overlapping socket_ops path: a deleted network name is a
  // connection reset. The IOCP slot-0 path keeps its own weak-token rule via
  // complete_iocp_* and is not routed through this function.
  if (raw == ERROR_NETNAME_DELETED)
    return asio::error::connection_reset;
  return EC(raw, asio::error::get_system_category());
}

// Decodes a recv result: raw is 0 on success or the raw Winsock error value.
// Truncation (WSAEMSGSIZE/ERROR_MORE_DATA, or success with MSG_PARTIAL) is a
// successful receive whose length is the slot capacity and whose only flag is
// message_truncated. Other errors are not truncation.
inline EC decode_recv(int raw, DWORD native_flags, N reported, N capacity,
                      N& bytes, F& flags) noexcept {
  if (raw == WSAEMSGSIZE || raw == ERROR_MORE_DATA ||
      (raw == 0 && (native_flags & MSG_PARTIAL) != 0)) {
    bytes = capacity;
    flags = static_cast<F>(asio::mmsg::message_truncated);
    return {};
  }
  if (raw != 0)
    return win_error(raw);
  bytes = reported;
  flags = 0;
  return {};
}

// Non-overlapping send: WSASendTo when a destination is given, otherwise
// WSASend. lpOverlapped and the completion routine are both null.
inline EC win_send(SOCKET s, WSABUF* b, DWORD n,
                   const asio::ip::udp::endpoint* to, N& bytes) noexcept {
  DWORD local_bytes = 0;
  DWORD local_flags = 0;
  int result;
  if (to) {
    result = ::WSASendTo(s, b, n, &local_bytes, local_flags, to->data(),
                         static_cast<int>(to->size()), nullptr, nullptr);
  } else {
    result = ::WSASend(s, b, n, &local_bytes, local_flags, nullptr, nullptr);
  }
  if (result != 0) {
    const int raw = ::WSAGetLastError();
    return win_error(raw);
  }
  bytes = static_cast<N>(local_bytes);
  return {};
}

// Non-overlapping receive: WSARecvFrom when a source endpoint is given,
// otherwise WSARecv. The private source's address length is reinitialized from
// capacity each call and resized to the received length on success or
// truncation. Truncation reports the slot's byte capacity.
inline EC win_recv(SOCKET s, WSABUF* b, DWORD n, asio::ip::udp::endpoint* from,
                   N capacity, N& bytes, F& flags) noexcept {
  DWORD local_bytes = 0;
  DWORD local_flags = 0;
  int result;
  int len = static_cast<int>(capacity);
  if (from) {
    result = ::WSARecvFrom(s, b, n, &local_bytes, &local_flags, from->data(),
                           &len, nullptr, nullptr);
  } else {
    result = ::WSARecv(s, b, n, &local_bytes, &local_flags, nullptr, nullptr);
  }
  const int raw = (result == 0) ? 0 : ::WSAGetLastError();
  N slot_capacity = 0;
  for (DWORD i = 0; i < n; ++i)
    slot_capacity += static_cast<N>(b[i].len);
  EC ec = decode_recv(raw, local_flags, static_cast<N>(local_bytes),
                      slot_capacity, bytes, flags);
  if (ec)
    return ec;
  if (from)
    from->resize(static_cast<std::size_t>(len));
  return {};
}

// Batch attempt on Windows: runs the non-overlapping loop over the prepared
// prefix and stops at the first failure or would-block.
template <kind K, class M>
outcome try_native(SOCKET s, std::span<M> prefix, small_mmsg_list& list,
                   batch_result<K>& out) noexcept {
  std::size_t completed = 0;
  for (std::size_t i = 0; i < prefix.size(); ++i) {
    EC ec{};
    N bytes = 0;
    if constexpr (is_receive_v<K>) {
      auto& slot = out[i];
      if constexpr (has_address_v<K>) {
        const std::size_t addr_capacity = slot.source().capacity();
        ec = win_recv(s, list.first(i),
                      static_cast<DWORD>(list.layout[i].segments),
                      &slot.source(), addr_capacity, bytes, slot.flags);
      } else {
        ec = win_recv(s, list.first(i),
                      static_cast<DWORD>(list.layout[i].segments), nullptr, 0,
                      bytes, slot.flags);
      }
      if (!ec) {
        slot.bytes = bytes;
        ++completed;
        continue;
      }
    } else {
      const asio::ip::udp::endpoint* to = nullptr;
      if constexpr (has_address_v<K>)
        to = &prefix[i].destination;
      ec = win_send(s, list.first(i), static_cast<DWORD>(list.layout[i].segments),
                    to, bytes);
      if (!ec) {
        out[i].bytes = bytes;
        ++completed;
        continue;
      }
    }
    if (completed > 0)
      return {{}, completed};
    return {ec, 0};
  }
  return {{}, completed};
}

#elif defined(ASIO_MMSG_BACKEND_REACTIVE)
// POSIX batch system call. Defined in detail/impl/mmsg_ops.ipp.
ASIO_DECL outcome posix_batch(asio::detail::socket_type s, bool receive,
                              ::mmsghdr* h, unsigned n);

// Interprets a non-negative sendmmsg/recvmmsg return value. A non-empty
// request that returns zero datagrams made no progress: report would_block so
// callers do not spin or stop early. An empty request (requested == 0) is a
// successful zero-datagram completion.
inline outcome posix_nonnegative(int ret, unsigned requested) noexcept {
  if (ret == 0 && requested > 0)
    return {asio::error::would_block, 0};
  return {{}, static_cast<N>(ret)};
}

// Fills one native mmsghdr: zeroes the whole header, sets iov and address
// pointers, and never reuses stale output flags.
template <kind K, class M>
void fill_header(::mmsghdr& h, const M& msg, slot_layout slot,
                 ::iovec* first, slot_result<K>& out) noexcept {
  std::memset(&h, 0, sizeof(h));
  h.msg_hdr.msg_iov = first;
  h.msg_hdr.msg_iovlen =
      static_cast<decltype(h.msg_hdr.msg_iovlen)>(slot.segments);
  if constexpr (has_address_v<K>) {
    if constexpr (is_receive_v<K>) {
      h.msg_hdr.msg_name = out.source().data();
      h.msg_hdr.msg_namelen = static_cast<socklen_t>(out.source().capacity());
    } else {
      h.msg_hdr.msg_name =
          const_cast<void*>(static_cast<const void*>(msg.destination.data()));
      h.msg_hdr.msg_namelen = static_cast<socklen_t>(msg.destination.size());
    }
  } else {
    h.msg_hdr.msg_name = nullptr;
    h.msg_hdr.msg_namelen = 0;
  }
}

// POSIX batch attempt: fills the headers for the prepared prefix, issues one
// sendmmsg/recvmmsg, and extracts the first k results.
template <kind K, class M>
outcome try_native(asio::detail::socket_type s, std::span<M> prefix,
                   small_mmsg_list& list, batch_result<K>& out) noexcept {
  for (std::size_t i = 0; i < prefix.size(); ++i) {
    fill_header<K>(list.headers[i], prefix[i], list.layout[i], list.first(i),
                   out[i]);
  }
  outcome res = posix_batch(s, is_receive_v<K>, list.headers.data(),
                            static_cast<unsigned>(prefix.size()));
  if (res.ec)
    return res;
  for (std::size_t i = 0; i < res.count; ++i) {
    auto& slot = out[i];
    slot.bytes = list.headers[i].msg_len;
    if constexpr (is_receive_v<K>) {
      slot.flags = (list.headers[i].msg_hdr.msg_flags & MSG_TRUNC)
                       ? static_cast<F>(asio::mmsg::message_truncated)
                       : 0;
      if constexpr (has_address_v<K>)
        slot.source().resize(list.headers[i].msg_hdr.msg_namelen);
    }
  }
  return res;
}
#endif

// Tries the prepared batch. Only a non-empty preflighted slice is accepted.
template <kind K, class M>
outcome try_batch(asio::detail::socket_type s, std::span<M> msgs,
                  small_mmsg_list& list, batch_result<K>& out) noexcept {
  if (msgs.empty())
    return {{}, 0};
  plan_step step = prepare_batch<K>(msgs, list, out);
  if (step.ec || step.limit == 0)
    return {step.ec, 0};
  return try_native<K>(s, msgs.first(step.limit), list, out);
}

// Ensures the native socket can be tried in non-blocking mode. On Windows the
// internal (not user-set) non-blocking flag is enabled only when unset; POSIX
// relies on MSG_DONTWAIT and never changes the fd mode.
template <class P>
void ensure_native(native_service<P>& svc, native_impl<P>& impl,
                   EC& ec) noexcept {
  ec.clear();
#if defined(ASIO_MMSG_BACKEND_IOCP)
  if ((impl.state_ & asio::detail::socket_ops::non_blocking) == 0)
    svc.native_non_blocking(impl, true, ec);
#else
  (void)svc;
  (void)impl;
#endif
}

// Waits until the socket is ready for the direction implied by K.
template <kind K>
void wait_ready(asio::detail::socket_type s,
                asio::detail::socket_ops::state_type state, EC& ec) {
  for (;;) {
    ec.clear();
    if constexpr (is_receive_v<K>)
      asio::detail::socket_ops::poll_read(s, state, -1, ec);
    else
      asio::detail::socket_ops::poll_write(s, state, -1, ec);
    if (ec.value() == static_cast<int>(asio::error::interrupted))
      continue;
    return;
  }
}

// Synchronous single round: try the batch, commit any progress immediately,
// and wait only when nothing was done, the socket would block, and the user
// did not request non-blocking mode.
template <kind K, class P, class M>
N sync_some(native_service<P>& svc, native_impl<P>& impl, std::span<M> prefix,
            EC& ec) {
  ensure_native(svc, impl, ec);
  if (ec)
    return 0;

  for (;;) {
    small_mmsg_list list;
    batch_result<K> out;
    outcome res = try_batch<K>(impl.socket_, prefix, list, out);
    if (res.count > 0) {
      out.commit(prefix, res.count);
      ec.clear();
      return res.count;
    }
    if (!is_blocked(res.ec)) {
      ec = res.ec;
      return 0;
    }
    if ((impl.state_ & asio::detail::socket_ops::user_set_non_blocking) != 0) {
      ec = res.ec;
      return 0;
    }
    wait_ready<K>(impl.socket_, impl.state_, ec);
    if (ec)
      return 0;
  }
}

} // namespace asio::mmsg::detail

#if defined(ASIO_HEADER_ONLY) && defined(ASIO_MMSG_BACKEND_REACTIVE)
# include <mmsg/detail/impl/mmsg_ops.ipp>
#endif

#endif
