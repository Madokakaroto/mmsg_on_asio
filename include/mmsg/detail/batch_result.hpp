// Copyright (c) 2026-12-20 180185184@qq.com
// SPDX-License-Identifier: BSL-1.0

#ifndef ASIO_MMSG_DETAIL_BATCH_RESULT_HPP
#define ASIO_MMSG_DETAIL_BATCH_RESULT_HPP

#include <mmsg/detail/config.hpp>
#include <mmsg/detail/message_traits.hpp>
#include <mmsg/detail/small_mmsg_list.hpp>
#include <mmsg/mmsg_types.hpp>
#include <asio/error.hpp>
#include <asio/ip/udp.hpp>
#include <asio/socket_base.hpp>
#include <algorithm>
#include <cstddef>
#include <span>

namespace asio::mmsg::detail {

using EC = asio::error_code;
using N = std::size_t;
using F = asio::socket_base::message_flags;

// Final or per-attempt datagram count.
struct outcome {
  EC ec{};
  N count{};
};

// A step that may only perform socket I/O when limit > 0.
struct plan_step {
  EC ec{};
  N limit{};
};

// Fixed order: non-zero flags, empty, closed, otherwise capped by the batch
// limit.
inline plan_step preflight(asio::socket_base::message_flags flags, N size,
                           bool open) noexcept {
  if (flags != 0)
    return {asio::error::invalid_argument, 0};
  if (size == 0)
    return {{}, 0};
  if (!open)
    return {asio::error::bad_descriptor, 0};
  return {{}, (std::min)(size, asio::mmsg::max_batch_size)};
}

// Single-round result: any progress clears the error; zero progress keeps it.
inline outcome finish_prefix(N done, EC first_error) noexcept {
  if (done > 0)
    return {{}, done};
  return {first_error, 0};
}

// Errors that mean "would block, try again later".
inline bool is_blocked(EC ec) noexcept {
  return ec == asio::error::would_block || ec == asio::error::try_again;
}

// Per-slot staged metadata. Sends carry only the byte count; receives add
// flags; recv_from additionally keeps the private source endpoint.
template <kind K, bool Receive = is_receive_v<K>, bool Address = has_address_v<K>>
struct slot_result_impl {
  N bytes = 0;
};

template <kind K>
struct slot_result_impl<K, true, false> {
  N bytes = 0;
  F flags = 0;
};

template <kind K>
struct slot_result_impl<K, true, true> {
  N bytes = 0;
  F flags = 0;

  const asio::ip::udp::endpoint& source() const noexcept { return source_; }
  asio::ip::udp::endpoint& source() noexcept { return source_; }
  void set_source(const asio::ip::udp::endpoint& ep) noexcept { source_ = ep; }

private:
  asio::ip::udp::endpoint source_{};
};

template <kind K>
struct slot_result : slot_result_impl<K> {};

// Staged results for one round. Only commit() may modify the caller's
// descriptors; destroying an uncommitted result leaves them untouched.
template <kind K>
class batch_result {
public:
  [[nodiscard]] bool reset(N n) noexcept {
    if (!slots_.reset(n))
      return false;
    for (N i = 0; i < n; ++i)
      slots_[i] = slot_result<K>{};
    return true;
  }

  slot_result<K>& operator[](N i) noexcept { return slots_[i]; }
  const slot_result<K>& operator[](N i) const noexcept { return slots_[i]; }
  N size() const noexcept { return slots_.size(); }
  bool uses_heap() const noexcept { return slots_.uses_heap(); }

  template <class M>
  void commit(std::span<M> msgs, N k) const {
    k = (std::min)(k, slots_.size());
    for (N i = 0; i < k; ++i) {
      msgs[i].bytes_transferred = slots_[i].bytes;
      if constexpr (is_receive_v<K>) {
        msgs[i].flags = slots_[i].flags;
        if constexpr (has_address_v<K>)
          msgs[i].source = slots_[i].source();
      }
    }
  }

private:
  small_array<slot_result<K>, inline_batch_size> slots_;
};

} // namespace asio::mmsg::detail

#endif
