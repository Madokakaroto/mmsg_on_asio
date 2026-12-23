// Copyright (c) 2026-12-20 180185184@qq.com
// SPDX-License-Identifier: BSL-1.0

#ifndef ASIO_MMSG_SOCKET_VIEW_HPP
#define ASIO_MMSG_SOCKET_VIEW_HPP

#include <mmsg/detail/config.hpp>
#include <mmsg/detail/message_traits.hpp>
#include <mmsg/detail/socket_service_bridge.hpp>

#if defined(ASIO_MMSG_BACKEND_IOCP)
# include <mmsg/detail/win_iocp/win_iocp_mmsg_service.hpp>
#elif defined(ASIO_MMSG_BACKEND_REACTIVE)
# include <mmsg/detail/reactive/reactive_mmsg_service.hpp>
#endif

#include <asio/any_io_executor.hpp>
#include <asio/async_result.hpp>
#include <asio/basic_datagram_socket.hpp>
#include <asio/buffer.hpp>
#include <asio/completion_condition.hpp>
#include <asio/default_completion_token.hpp>
#include <asio/detail/non_const_lvalue.hpp>
#include <asio/detail/throw_error.hpp>
#include <asio/error.hpp>
#include <asio/error_code.hpp>
#include <asio/execution_context.hpp>
#include <asio/ip/udp.hpp>
#include <asio/socket_base.hpp>
#include <concepts>
#include <cstddef>
#include <span>
#include <type_traits>
#include <utility>

namespace asio::mmsg {

namespace detail {

#if defined(ASIO_MMSG_BACKEND_IOCP)
template <class P>
using active_service = asio::mmsg::detail::win_iocp_mmsg_service<P>;
#elif defined(ASIO_MMSG_BACKEND_REACTIVE)
template <class P>
using active_service = asio::mmsg::detail::reactive_mmsg_service<P>;
#endif

// Async initiation object: holds the service, impl and executor by value so a
// temporary view can be destroyed while the operation is pending.
template <asio::mmsg::detail::kind K, class P, class E>
struct initiate_some {
  using executor_type = E;

  active_service<P>* service_;
  asio::mmsg::detail::native_impl<P>* impl_;
  E executor_;

  E get_executor() const noexcept { return executor_; }

  template <class Handler, class M>
  void operator()(Handler&& h, std::span<M> msgs,
                  asio::socket_base::message_flags flags) const {
    asio::detail::non_const_lvalue<Handler> h2(h);
    service_->template async_some<K>(*impl_, msgs, flags, h2.value, executor_);
  }
};

struct view_access;

} // namespace detail

template <class P, class E = asio::any_io_executor>
  requires std::same_as<P, asio::ip::udp>
class basic_mmsg_socket_view;

using udp_mmsg_view = basic_mmsg_socket_view<asio::ip::udp>;

template <class P, class E>
basic_mmsg_socket_view(asio::basic_datagram_socket<P, E>&)
    -> basic_mmsg_socket_view<P, E>;

template <class P, class E>
  requires std::same_as<P, asio::ip::udp>
class basic_mmsg_socket_view {
  template <class P1, class E1>
    requires std::same_as<P1, asio::ip::udp>
  friend class basic_mmsg_socket_view;
  friend struct asio::mmsg::detail::view_access;

public:
  using protocol_type = P;
  using executor_type = E;
  using endpoint_type = typename P::endpoint;

  template <class E1>
  struct rebind_executor {
    using other = basic_mmsg_socket_view<P, E1>;
  };

  explicit basic_mmsg_socket_view(asio::basic_datagram_socket<P, E>& s)
      : impl_(&asio::mmsg::detail::socket_probe<P, E>::object(s)
                   .get_implementation()),
        service_(&asio::use_service<detail::active_service<P>>(
            asio::mmsg::detail::socket_probe<P, E>::object(s)
                .get_service()
                .context())),
        executor_(s.get_executor()) {}

  template <class E1>
    requires std::constructible_from<E, const E1&>
  basic_mmsg_socket_view(const basic_mmsg_socket_view<P, E1>& v)
      : impl_(v.impl_), service_(v.service_), executor_(v.executor_) {}

  basic_mmsg_socket_view(const basic_mmsg_socket_view&) = default;
  basic_mmsg_socket_view(basic_mmsg_socket_view&&) = default;
  basic_mmsg_socket_view& operator=(const basic_mmsg_socket_view&) = default;
  basic_mmsg_socket_view& operator=(basic_mmsg_socket_view&&) = default;

  E get_executor() const noexcept { return executor_; }

  // ---- sync send_to / recv_from ----
  template <class R>
    requires asio::mmsg::detail::message_range<asio::mmsg::detail::kind::send_to,
                                               P, R>
  std::size_t sendmmsg_to_some(R&& r, asio::socket_base::message_flags f,
                               asio::error_code& ec) const {
    return sync_impl<asio::mmsg::detail::kind::send_to>(
        std::forward<R>(r), f, ec);
  }
  template <class R, detail::flag_arg F>
    requires detail::message_range<detail::kind::send_to, P, R> &&
             (!std::same_as<F, asio::socket_base::message_flags>)
  std::size_t sendmmsg_to_some(R&& r, F f, asio::error_code& ec) const {
    return sendmmsg_to_some(std::forward<R>(r), detail::normalize_flags(f), ec);
  }
  template <class R>
    requires asio::mmsg::detail::message_range<asio::mmsg::detail::kind::send_to,
                                               P, R>
  std::size_t sendmmsg_to_some(R&& r, asio::error_code& ec) const {
    return sendmmsg_to_some(std::forward<R>(r), 0, ec);
  }
  template <class R>
    requires asio::mmsg::detail::message_range<asio::mmsg::detail::kind::send_to,
                                               P, R>
  std::size_t sendmmsg_to_some(R&& r,
                               asio::socket_base::message_flags f) const {
    asio::error_code ec;
    const std::size_t n = sendmmsg_to_some(std::forward<R>(r), f, ec);
    asio::detail::throw_error(ec, "sendmmsg_to_some");
    return n;
  }
  template <class R, detail::flag_arg F>
    requires detail::message_range<detail::kind::send_to, P, R> &&
             (!std::same_as<F, asio::socket_base::message_flags>)
  std::size_t sendmmsg_to_some(R&& r, F f) const {
    return sendmmsg_to_some(std::forward<R>(r), detail::normalize_flags(f));
  }
  template <class R>
    requires asio::mmsg::detail::message_range<asio::mmsg::detail::kind::send_to,
                                               P, R>
  std::size_t sendmmsg_to_some(R&& r) const {
    return sendmmsg_to_some(std::forward<R>(r), 0);
  }

  template <class R>
    requires asio::mmsg::detail::message_range<asio::mmsg::detail::kind::recv_from,
                                               P, R>
  std::size_t recvmmsg_from_some(R&& r, asio::socket_base::message_flags f,
                                 asio::error_code& ec) const {
    return sync_impl<asio::mmsg::detail::kind::recv_from>(
        std::forward<R>(r), f, ec);
  }
  template <class R, detail::flag_arg F>
    requires detail::message_range<detail::kind::recv_from, P, R> &&
             (!std::same_as<F, asio::socket_base::message_flags>)
  std::size_t recvmmsg_from_some(R&& r, F f, asio::error_code& ec) const {
    return recvmmsg_from_some(std::forward<R>(r), detail::normalize_flags(f), ec);
  }
  template <class R>
    requires asio::mmsg::detail::message_range<asio::mmsg::detail::kind::recv_from,
                                               P, R>
  std::size_t recvmmsg_from_some(R&& r, asio::error_code& ec) const {
    return recvmmsg_from_some(std::forward<R>(r), 0, ec);
  }
  template <class R>
    requires asio::mmsg::detail::message_range<asio::mmsg::detail::kind::recv_from,
                                               P, R>
  std::size_t recvmmsg_from_some(R&& r,
                                 asio::socket_base::message_flags f) const {
    asio::error_code ec;
    const std::size_t n = recvmmsg_from_some(std::forward<R>(r), f, ec);
    asio::detail::throw_error(ec, "recvmmsg_from_some");
    return n;
  }
  template <class R, detail::flag_arg F>
    requires detail::message_range<detail::kind::recv_from, P, R> &&
             (!std::same_as<F, asio::socket_base::message_flags>)
  std::size_t recvmmsg_from_some(R&& r, F f) const {
    return recvmmsg_from_some(std::forward<R>(r), detail::normalize_flags(f));
  }
  template <class R>
    requires asio::mmsg::detail::message_range<asio::mmsg::detail::kind::recv_from,
                                               P, R>
  std::size_t recvmmsg_from_some(R&& r) const {
    return recvmmsg_from_some(std::forward<R>(r), 0);
  }

  // ---- sync connected send / recv ----
  template <class R>
    requires asio::mmsg::detail::message_range<asio::mmsg::detail::kind::send, P,
                                               R>
  std::size_t sendmmsg_some(R&& r, asio::socket_base::message_flags f,
                            asio::error_code& ec) const {
    return sync_impl<asio::mmsg::detail::kind::send>(std::forward<R>(r), f, ec);
  }
  template <class R, detail::flag_arg F>
    requires detail::message_range<detail::kind::send, P, R> &&
             (!std::same_as<F, asio::socket_base::message_flags>)
  std::size_t sendmmsg_some(R&& r, F f, asio::error_code& ec) const {
    return sendmmsg_some(std::forward<R>(r), detail::normalize_flags(f), ec);
  }
  template <class R>
    requires asio::mmsg::detail::message_range<asio::mmsg::detail::kind::send, P,
                                               R>
  std::size_t sendmmsg_some(R&& r, asio::error_code& ec) const {
    return sendmmsg_some(std::forward<R>(r), 0, ec);
  }
  template <class R>
    requires asio::mmsg::detail::message_range<asio::mmsg::detail::kind::send, P,
                                               R>
  std::size_t sendmmsg_some(R&& r,
                            asio::socket_base::message_flags f) const {
    asio::error_code ec;
    const std::size_t n = sendmmsg_some(std::forward<R>(r), f, ec);
    asio::detail::throw_error(ec, "sendmmsg_some");
    return n;
  }
  template <class R, detail::flag_arg F>
    requires detail::message_range<detail::kind::send, P, R> &&
             (!std::same_as<F, asio::socket_base::message_flags>)
  std::size_t sendmmsg_some(R&& r, F f) const {
    return sendmmsg_some(std::forward<R>(r), detail::normalize_flags(f));
  }
  template <class R>
    requires asio::mmsg::detail::message_range<asio::mmsg::detail::kind::send, P,
                                               R>
  std::size_t sendmmsg_some(R&& r) const {
    return sendmmsg_some(std::forward<R>(r), 0);
  }

  template <class R>
    requires asio::mmsg::detail::message_range<asio::mmsg::detail::kind::recv, P,
                                               R>
  std::size_t recvmmsg_some(R&& r, asio::socket_base::message_flags f,
                            asio::error_code& ec) const {
    return sync_impl<asio::mmsg::detail::kind::recv>(std::forward<R>(r), f, ec);
  }
  template <class R, detail::flag_arg F>
    requires detail::message_range<detail::kind::recv, P, R> &&
             (!std::same_as<F, asio::socket_base::message_flags>)
  std::size_t recvmmsg_some(R&& r, F f, asio::error_code& ec) const {
    return recvmmsg_some(std::forward<R>(r), detail::normalize_flags(f), ec);
  }
  template <class R>
    requires asio::mmsg::detail::message_range<asio::mmsg::detail::kind::recv, P,
                                               R>
  std::size_t recvmmsg_some(R&& r, asio::error_code& ec) const {
    return recvmmsg_some(std::forward<R>(r), 0, ec);
  }
  template <class R>
    requires asio::mmsg::detail::message_range<asio::mmsg::detail::kind::recv, P,
                                               R>
  std::size_t recvmmsg_some(R&& r,
                            asio::socket_base::message_flags f) const {
    asio::error_code ec;
    const std::size_t n = recvmmsg_some(std::forward<R>(r), f, ec);
    asio::detail::throw_error(ec, "recvmmsg_some");
    return n;
  }
  template <class R, detail::flag_arg F>
    requires detail::message_range<detail::kind::recv, P, R> &&
             (!std::same_as<F, asio::socket_base::message_flags>)
  std::size_t recvmmsg_some(R&& r, F f) const {
    return recvmmsg_some(std::forward<R>(r), detail::normalize_flags(f));
  }
  template <class R>
    requires asio::mmsg::detail::message_range<asio::mmsg::detail::kind::recv, P,
                                               R>
  std::size_t recvmmsg_some(R&& r) const {
    return recvmmsg_some(std::forward<R>(r), 0);
  }

  // ---- async send_to / recv_from ----
  // Integer types usable as flags are excluded from the token overloads.
  template <class T>
  static constexpr bool is_flag_like_v = detail::flag_arg<T>;

  template <class R, class Token = asio::default_completion_token_t<E>>
    requires asio::mmsg::detail::message_range<
                 asio::mmsg::detail::kind::send_to, P, R> &&
             asio::completion_token_for<Token, void(asio::error_code,
                                                    std::size_t)>
  decltype(auto) async_sendmmsg_to_some(
      R&& r, asio::socket_base::message_flags f,
      Token&& t = asio::default_completion_token_t<E>{}) const {
    return async_impl<asio::mmsg::detail::kind::send_to>(
        std::forward<R>(r), f, std::forward<Token>(t));
  }
  template <class R, detail::flag_arg F,
            class Token = asio::default_completion_token_t<E>>
    requires detail::message_range<detail::kind::send_to, P, R> &&
             (!std::same_as<F, asio::socket_base::message_flags>) &&
             asio::completion_token_for<Token, void(asio::error_code,
                                                    std::size_t)>
  decltype(auto) async_sendmmsg_to_some(
      R&& r, F f, Token&& t = asio::default_completion_token_t<E>{}) const {
    return async_sendmmsg_to_some(std::forward<R>(r), detail::normalize_flags(f),
                                 std::forward<Token>(t));
  }
  template <class R, class Token = asio::default_completion_token_t<E>>
    requires asio::mmsg::detail::message_range<
                 asio::mmsg::detail::kind::send_to, P, R> &&
             (!is_flag_like_v<Token>) &&
             asio::completion_token_for<Token, void(asio::error_code,
                                                    std::size_t)>
  decltype(auto) async_sendmmsg_to_some(
      R&& r, Token&& t = asio::default_completion_token_t<E>{}) const {
    return async_impl<asio::mmsg::detail::kind::send_to>(
        std::forward<R>(r), 0, std::forward<Token>(t));
  }

  template <class R, class Token = asio::default_completion_token_t<E>>
    requires asio::mmsg::detail::message_range<
                 asio::mmsg::detail::kind::recv_from, P, R> &&
             asio::completion_token_for<Token, void(asio::error_code,
                                                    std::size_t)>
  decltype(auto) async_recvmmsg_from_some(
      R&& r, asio::socket_base::message_flags f,
      Token&& t = asio::default_completion_token_t<E>{}) const {
    return async_impl<asio::mmsg::detail::kind::recv_from>(
        std::forward<R>(r), f, std::forward<Token>(t));
  }
  template <class R, detail::flag_arg F,
            class Token = asio::default_completion_token_t<E>>
    requires detail::message_range<detail::kind::recv_from, P, R> &&
             (!std::same_as<F, asio::socket_base::message_flags>) &&
             asio::completion_token_for<Token, void(asio::error_code,
                                                    std::size_t)>
  decltype(auto) async_recvmmsg_from_some(
      R&& r, F f, Token&& t = asio::default_completion_token_t<E>{}) const {
    return async_recvmmsg_from_some(
        std::forward<R>(r), detail::normalize_flags(f), std::forward<Token>(t));
  }
  template <class R, class Token = asio::default_completion_token_t<E>>
    requires asio::mmsg::detail::message_range<
                 asio::mmsg::detail::kind::recv_from, P, R> &&
             (!is_flag_like_v<Token>) &&
             asio::completion_token_for<Token, void(asio::error_code,
                                                    std::size_t)>
  decltype(auto) async_recvmmsg_from_some(
      R&& r, Token&& t = asio::default_completion_token_t<E>{}) const {
    return async_impl<asio::mmsg::detail::kind::recv_from>(
        std::forward<R>(r), 0, std::forward<Token>(t));
  }

  // ---- async connected send / recv ----
  template <class R, class Token = asio::default_completion_token_t<E>>
    requires asio::mmsg::detail::message_range<asio::mmsg::detail::kind::send,
                                               P, R> &&
             asio::completion_token_for<Token, void(asio::error_code,
                                                    std::size_t)>
  decltype(auto) async_sendmmsg_some(
      R&& r, asio::socket_base::message_flags f,
      Token&& t = asio::default_completion_token_t<E>{}) const {
    return async_impl<asio::mmsg::detail::kind::send>(
        std::forward<R>(r), f, std::forward<Token>(t));
  }
  template <class R, detail::flag_arg F,
            class Token = asio::default_completion_token_t<E>>
    requires detail::message_range<detail::kind::send, P, R> &&
             (!std::same_as<F, asio::socket_base::message_flags>) &&
             asio::completion_token_for<Token, void(asio::error_code,
                                                    std::size_t)>
  decltype(auto) async_sendmmsg_some(
      R&& r, F f, Token&& t = asio::default_completion_token_t<E>{}) const {
    return async_sendmmsg_some(std::forward<R>(r), detail::normalize_flags(f),
                              std::forward<Token>(t));
  }
  template <class R, class Token = asio::default_completion_token_t<E>>
    requires asio::mmsg::detail::message_range<asio::mmsg::detail::kind::send,
                                               P, R> &&
             (!is_flag_like_v<Token>) &&
             asio::completion_token_for<Token, void(asio::error_code,
                                                    std::size_t)>
  decltype(auto) async_sendmmsg_some(
      R&& r, Token&& t = asio::default_completion_token_t<E>{}) const {
    return async_impl<asio::mmsg::detail::kind::send>(
        std::forward<R>(r), 0, std::forward<Token>(t));
  }

  template <class R, class Token = asio::default_completion_token_t<E>>
    requires asio::mmsg::detail::message_range<asio::mmsg::detail::kind::recv,
                                               P, R> &&
             asio::completion_token_for<Token, void(asio::error_code,
                                                    std::size_t)>
  decltype(auto) async_recvmmsg_some(
      R&& r, asio::socket_base::message_flags f,
      Token&& t = asio::default_completion_token_t<E>{}) const {
    return async_impl<asio::mmsg::detail::kind::recv>(
        std::forward<R>(r), f, std::forward<Token>(t));
  }
  template <class R, detail::flag_arg F,
            class Token = asio::default_completion_token_t<E>>
    requires detail::message_range<detail::kind::recv, P, R> &&
             (!std::same_as<F, asio::socket_base::message_flags>) &&
             asio::completion_token_for<Token, void(asio::error_code,
                                                    std::size_t)>
  decltype(auto) async_recvmmsg_some(
      R&& r, F f, Token&& t = asio::default_completion_token_t<E>{}) const {
    return async_recvmmsg_some(std::forward<R>(r), detail::normalize_flags(f),
                              std::forward<Token>(t));
  }
  template <class R, class Token = asio::default_completion_token_t<E>>
    requires asio::mmsg::detail::message_range<asio::mmsg::detail::kind::recv,
                                               P, R> &&
             (!is_flag_like_v<Token>) &&
             asio::completion_token_for<Token, void(asio::error_code,
                                                    std::size_t)>
  decltype(auto) async_recvmmsg_some(
      R&& r, Token&& t = asio::default_completion_token_t<E>{}) const {
    return async_impl<asio::mmsg::detail::kind::recv>(
        std::forward<R>(r), 0, std::forward<Token>(t));
  }

private:
  template <asio::mmsg::detail::kind K, class R>
  std::size_t sync_impl(R&& r, asio::socket_base::message_flags f,
                        asio::error_code& ec) const {
    auto msgs = asio::mmsg::detail::to_span<K, P>(std::forward<R>(r));
    return service_->template some<K>(*impl_, msgs, f, ec);
  }

  template <asio::mmsg::detail::kind K, class R, class Token>
  decltype(auto) async_impl(R&& r, asio::socket_base::message_flags f,
                            Token&& token) const {
    auto msgs = asio::mmsg::detail::to_span<K, P>(std::forward<R>(r));
    return asio::async_initiate<Token, void(asio::error_code, std::size_t)>(
        detail::initiate_some<K, P, E>{service_, impl_, executor_}, token, msgs,
        f);
  }

  asio::mmsg::detail::native_impl<P>* impl_;
  detail::active_service<P>* service_;
  E executor_;
};

} // namespace asio::mmsg

#endif
