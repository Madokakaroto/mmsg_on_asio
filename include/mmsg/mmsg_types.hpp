// Copyright (c) 2026-12-20 180185184@qq.com
// SPDX-License-Identifier: BSL-1.0

#ifndef ASIO_MMSG_TYPES_HPP
#define ASIO_MMSG_TYPES_HPP

#include <mmsg/detail/config.hpp>
#include <asio/buffer.hpp>
#include <asio/socket_base.hpp>
#include <cstddef>
#include <ranges>
#include <type_traits>

namespace asio::mmsg {

inline constexpr std::size_t max_batch_size = 1024;

inline constexpr asio::socket_base::message_flags message_truncated =
#if defined(ASIO_MMSG_BACKEND_IOCP)
    MSG_PARTIAL;
#else
    MSG_TRUNC;
#endif

// The descriptors own their metadata but borrow the payload storage.
template <typename ConstBufferSequence = asio::const_buffer>
struct send_message {
  ConstBufferSequence buffers{};
  std::size_t bytes_transferred = 0;
};

template <typename Endpoint, typename ConstBufferSequence = asio::const_buffer>
struct send_to_message {
  ConstBufferSequence buffers{};
  Endpoint destination{};
  std::size_t bytes_transferred = 0;
};

template <typename MutableBufferSequence = asio::mutable_buffer>
struct recv_message {
  MutableBufferSequence buffers{};
  std::size_t bytes_transferred = 0;
  asio::socket_base::message_flags flags = 0;
};

template <typename Endpoint, typename MutableBufferSequence = asio::mutable_buffer>
struct recv_from_message {
  MutableBufferSequence buffers{};
  Endpoint source{};
  std::size_t bytes_transferred = 0;
  asio::socket_base::message_flags flags = 0;
};

template <typename R>
concept mutable_message_range =
    std::ranges::contiguous_range<R> &&
    std::ranges::sized_range<R> &&
    std::ranges::borrowed_range<R> &&
    (!std::is_const_v<std::remove_reference_t<std::ranges::range_reference_t<R>>>);

} // namespace asio::mmsg

#endif
