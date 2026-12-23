// Copyright (c) 2026-12-20 180185184@qq.com
// SPDX-License-Identifier: BSL-1.0

#ifndef ASIO_MMSG_DETAIL_SOCKET_SERVICE_BRIDGE_HPP
#define ASIO_MMSG_DETAIL_SOCKET_SERVICE_BRIDGE_HPP

#include <mmsg/detail/config.hpp>
#include <asio/basic_datagram_socket.hpp>
#include <asio/basic_socket.hpp>

#if defined(ASIO_MMSG_BACKEND_IOCP)
# include <asio/detail/win_iocp_socket_service.hpp>
#elif defined(ASIO_MMSG_BACKEND_REACTIVE)
# include <asio/detail/reactive_socket_service.hpp>
#endif

namespace asio::mmsg::detail {

// Derived-class member-pointer probe for the protected basic_socket::impl_.
// socket_probe is never instantiated; it only forms the member pointer inside
// a member of the derived class, which is permitted by [class.protected].
template <class P, class E>
struct socket_probe : asio::basic_socket<P, E> {
  static decltype(auto) object(asio::basic_datagram_socket<P, E>& s) noexcept {
    constexpr auto pm = &socket_probe::impl_;
    return (s.*pm);
  }
};

#if defined(ASIO_MMSG_BACKEND_IOCP)
template <class P>
using native_service = asio::detail::win_iocp_socket_service<P>;
#elif defined(ASIO_MMSG_BACKEND_REACTIVE)
template <class P>
using native_service = asio::detail::reactive_socket_service<P>;
#endif

template <class P>
using native_impl = typename native_service<P>::implementation_type;

// Never instantiated: only used to form pointers to the protected native
// start_*_op / do_start_op members and to name the cancellation type.
#if defined(ASIO_MMSG_BACKEND_IOCP)
struct native_start_access : asio::detail::win_iocp_socket_service_base {
  static constexpr auto send = &native_start_access::start_send_op;
  static constexpr auto send_to = &native_start_access::start_send_to_op;
  static constexpr auto recv = &native_start_access::start_receive_op;
  static constexpr auto recv_from = &native_start_access::start_receive_from_op;
  using cancellation = iocp_op_cancellation;
};
#elif defined(ASIO_MMSG_BACKEND_REACTIVE)
struct native_start_access : asio::detail::reactive_socket_service_base {
  static constexpr auto start = &native_start_access::do_start_op;
  using cancellation = reactor_op_cancellation;
};
#endif

} // namespace asio::mmsg::detail

#endif
