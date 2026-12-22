#ifndef ASIO_MMSG_RECVMMSG_HPP
#define ASIO_MMSG_RECVMMSG_HPP

#include <mmsg/detail/config.hpp>
#include <mmsg/detail/composed.hpp>
#include <mmsg/mmsg_socket_view.hpp>

#include <asio/async_result.hpp>
#include <asio/completion_condition.hpp>
#include <asio/default_completion_token.hpp>
#include <asio/detail/throw_error.hpp>
#include <asio/error.hpp>
#include <cstddef>
#include <utility>

namespace asio {
ASIO_INLINE_NAMESPACE_BEGIN

namespace mmsg_detail = asio::mmsg::detail;

// ======== recvmmsg_from (kind::recv_from) ========

template <mmsg_detail::mmsg_view V, class R>
  requires mmsg_detail::message_range<mmsg_detail::kind::recv_from,
                                      typename V::protocol_type, R>
std::size_t recvmmsg_from(V v, R&& r) {
  return mmsg_detail::sync_throw<mmsg_detail::kind::recv_from>(
      std::move(v), std::forward<R>(r), 0, asio::transfer_all(),
      "recvmmsg_from");
}

template <mmsg_detail::mmsg_view V, class R>
  requires mmsg_detail::message_range<mmsg_detail::kind::recv_from,
                                      typename V::protocol_type, R>
std::size_t recvmmsg_from(V v, R&& r, asio::error_code& ec) {
  return mmsg_detail::sync_dispatch<mmsg_detail::kind::recv_from>(
      std::move(v), std::forward<R>(r), 0, ec);
}

template <mmsg_detail::mmsg_view V, class R, class F>
  requires mmsg_detail::message_range<mmsg_detail::kind::recv_from,
                                      typename V::protocol_type, R> &&
           mmsg_detail::flag_arg<F>
std::size_t recvmmsg_from(V v, R&& r, F f) {
  return mmsg_detail::sync_throw<mmsg_detail::kind::recv_from>(
      std::move(v), std::forward<R>(r), static_cast<asio::socket_base::message_flags>(f),
      asio::transfer_all(), "recvmmsg_from");
}

template <mmsg_detail::mmsg_view V, class R, class F>
  requires mmsg_detail::message_range<mmsg_detail::kind::recv_from,
                                      typename V::protocol_type, R> &&
           mmsg_detail::flag_arg<F>
std::size_t recvmmsg_from(V v, R&& r, F f, asio::error_code& ec) {
  return mmsg_detail::sync_dispatch<mmsg_detail::kind::recv_from>(
      std::move(v), std::forward<R>(r),
      static_cast<asio::socket_base::message_flags>(f), ec);
}

template <mmsg_detail::mmsg_view V, class R, class C>
  requires mmsg_detail::message_range<mmsg_detail::kind::recv_from,
                                      typename V::protocol_type, R> &&
           mmsg_detail::condition_arg<C>
std::size_t recvmmsg_from(V v, R&& r, C cond) {
  return mmsg_detail::sync_throw<mmsg_detail::kind::recv_from>(
      std::move(v), std::forward<R>(r), 0, std::move(cond), "recvmmsg_from");
}

template <mmsg_detail::mmsg_view V, class R, class C>
  requires mmsg_detail::message_range<mmsg_detail::kind::recv_from,
                                      typename V::protocol_type, R> &&
           mmsg_detail::condition_arg<C>
std::size_t recvmmsg_from(V v, R&& r, C cond, asio::error_code& ec) {
  return mmsg_detail::sync_dispatch<mmsg_detail::kind::recv_from>(
      std::move(v), std::forward<R>(r), 0, std::move(cond), ec);
}

template <mmsg_detail::mmsg_view V, class R, class F, class C>
  requires mmsg_detail::message_range<mmsg_detail::kind::recv_from,
                                      typename V::protocol_type, R> &&
           mmsg_detail::flag_arg<F> && mmsg_detail::condition_arg<C>
std::size_t recvmmsg_from(V v, R&& r, F f, C cond) {
  return mmsg_detail::sync_throw<mmsg_detail::kind::recv_from>(
      std::move(v), std::forward<R>(r),
      static_cast<asio::socket_base::message_flags>(f), std::move(cond),
      "recvmmsg_from");
}

template <mmsg_detail::mmsg_view V, class R, class F, class C>
  requires mmsg_detail::message_range<mmsg_detail::kind::recv_from,
                                      typename V::protocol_type, R> &&
           mmsg_detail::flag_arg<F> && mmsg_detail::condition_arg<C>
std::size_t recvmmsg_from(V v, R&& r, F f, C cond, asio::error_code& ec) {
  return mmsg_detail::sync_dispatch<mmsg_detail::kind::recv_from>(
      std::move(v), std::forward<R>(r),
      static_cast<asio::socket_base::message_flags>(f), std::move(cond), ec);
}

template <mmsg_detail::mmsg_view V, class R,
          class Token = asio::default_completion_token_t<typename V::executor_type>>
  requires mmsg_detail::message_range<mmsg_detail::kind::recv_from,
                                      typename V::protocol_type, R> &&
           mmsg_detail::token_arg<Token> && (!mmsg_detail::flag_arg<Token>) &&
           (!mmsg_detail::condition_arg<Token>)
decltype(auto) async_recvmmsg_from(
    V v, R&& r,
    Token&& t = asio::default_completion_token_t<typename V::executor_type>{}) {
  return mmsg_detail::async_dispatch<mmsg_detail::kind::recv_from>(
      std::move(v), std::forward<R>(r), 0, asio::transfer_all(),
      std::forward<Token>(t));
}

template <mmsg_detail::mmsg_view V, class R, class F,
          class Token = asio::default_completion_token_t<typename V::executor_type>>
  requires mmsg_detail::message_range<mmsg_detail::kind::recv_from,
                                      typename V::protocol_type, R> &&
           mmsg_detail::flag_arg<F> && mmsg_detail::token_arg<Token> &&
           (!mmsg_detail::condition_arg<Token>)
decltype(auto) async_recvmmsg_from(
    V v, R&& r, F f,
    Token&& t = asio::default_completion_token_t<typename V::executor_type>{}) {
  return mmsg_detail::async_dispatch<mmsg_detail::kind::recv_from>(
      std::move(v), std::forward<R>(r),
      static_cast<asio::socket_base::message_flags>(f), asio::transfer_all(),
      std::forward<Token>(t));
}

template <mmsg_detail::mmsg_view V, class R, class C,
          class Token = asio::default_completion_token_t<typename V::executor_type>>
  requires mmsg_detail::message_range<mmsg_detail::kind::recv_from,
                                      typename V::protocol_type, R> &&
           mmsg_detail::condition_arg<C> && mmsg_detail::token_arg<Token>
decltype(auto) async_recvmmsg_from(
    V v, R&& r, C cond,
    Token&& t = asio::default_completion_token_t<typename V::executor_type>{}) {
  return mmsg_detail::async_dispatch<mmsg_detail::kind::recv_from>(
      std::move(v), std::forward<R>(r), 0, std::move(cond),
      std::forward<Token>(t));
}

template <mmsg_detail::mmsg_view V, class R, class F, class C,
          class Token = asio::default_completion_token_t<typename V::executor_type>>
  requires mmsg_detail::message_range<mmsg_detail::kind::recv_from,
                                      typename V::protocol_type, R> &&
           mmsg_detail::flag_arg<F> && mmsg_detail::condition_arg<C> &&
           mmsg_detail::token_arg<Token>
decltype(auto) async_recvmmsg_from(
    V v, R&& r, F f, C cond,
    Token&& t = asio::default_completion_token_t<typename V::executor_type>{}) {
  return mmsg_detail::async_dispatch<mmsg_detail::kind::recv_from>(
      std::move(v), std::forward<R>(r),
      static_cast<asio::socket_base::message_flags>(f), std::move(cond),
      std::forward<Token>(t));
}

// ======== recvmmsg (kind::recv, connected) ========

template <mmsg_detail::mmsg_view V, class R>
  requires mmsg_detail::message_range<mmsg_detail::kind::recv,
                                      typename V::protocol_type, R>
std::size_t recvmmsg(V v, R&& r) {
  return mmsg_detail::sync_throw<mmsg_detail::kind::recv>(
      std::move(v), std::forward<R>(r), 0, asio::transfer_all(), "recvmmsg");
}

template <mmsg_detail::mmsg_view V, class R>
  requires mmsg_detail::message_range<mmsg_detail::kind::recv,
                                      typename V::protocol_type, R>
std::size_t recvmmsg(V v, R&& r, asio::error_code& ec) {
  return mmsg_detail::sync_dispatch<mmsg_detail::kind::recv>(
      std::move(v), std::forward<R>(r), 0, ec);
}

template <mmsg_detail::mmsg_view V, class R, class F>
  requires mmsg_detail::message_range<mmsg_detail::kind::recv,
                                      typename V::protocol_type, R> &&
           mmsg_detail::flag_arg<F>
std::size_t recvmmsg(V v, R&& r, F f) {
  return mmsg_detail::sync_throw<mmsg_detail::kind::recv>(
      std::move(v), std::forward<R>(r),
      static_cast<asio::socket_base::message_flags>(f), asio::transfer_all(),
      "recvmmsg");
}

template <mmsg_detail::mmsg_view V, class R, class F>
  requires mmsg_detail::message_range<mmsg_detail::kind::recv,
                                      typename V::protocol_type, R> &&
           mmsg_detail::flag_arg<F>
std::size_t recvmmsg(V v, R&& r, F f, asio::error_code& ec) {
  return mmsg_detail::sync_dispatch<mmsg_detail::kind::recv>(
      std::move(v), std::forward<R>(r),
      static_cast<asio::socket_base::message_flags>(f), ec);
}

template <mmsg_detail::mmsg_view V, class R, class C>
  requires mmsg_detail::message_range<mmsg_detail::kind::recv,
                                      typename V::protocol_type, R> &&
           mmsg_detail::condition_arg<C>
std::size_t recvmmsg(V v, R&& r, C cond) {
  return mmsg_detail::sync_throw<mmsg_detail::kind::recv>(
      std::move(v), std::forward<R>(r), 0, std::move(cond), "recvmmsg");
}

template <mmsg_detail::mmsg_view V, class R, class C>
  requires mmsg_detail::message_range<mmsg_detail::kind::recv,
                                      typename V::protocol_type, R> &&
           mmsg_detail::condition_arg<C>
std::size_t recvmmsg(V v, R&& r, C cond, asio::error_code& ec) {
  return mmsg_detail::sync_dispatch<mmsg_detail::kind::recv>(
      std::move(v), std::forward<R>(r), 0, std::move(cond), ec);
}

template <mmsg_detail::mmsg_view V, class R, class F, class C>
  requires mmsg_detail::message_range<mmsg_detail::kind::recv,
                                      typename V::protocol_type, R> &&
           mmsg_detail::flag_arg<F> && mmsg_detail::condition_arg<C>
std::size_t recvmmsg(V v, R&& r, F f, C cond) {
  return mmsg_detail::sync_throw<mmsg_detail::kind::recv>(
      std::move(v), std::forward<R>(r),
      static_cast<asio::socket_base::message_flags>(f), std::move(cond),
      "recvmmsg");
}

template <mmsg_detail::mmsg_view V, class R, class F, class C>
  requires mmsg_detail::message_range<mmsg_detail::kind::recv,
                                      typename V::protocol_type, R> &&
           mmsg_detail::flag_arg<F> && mmsg_detail::condition_arg<C>
std::size_t recvmmsg(V v, R&& r, F f, C cond, asio::error_code& ec) {
  return mmsg_detail::sync_dispatch<mmsg_detail::kind::recv>(
      std::move(v), std::forward<R>(r),
      static_cast<asio::socket_base::message_flags>(f), std::move(cond), ec);
}

template <mmsg_detail::mmsg_view V, class R,
          class Token = asio::default_completion_token_t<typename V::executor_type>>
  requires mmsg_detail::message_range<mmsg_detail::kind::recv,
                                      typename V::protocol_type, R> &&
           mmsg_detail::token_arg<Token> && (!mmsg_detail::flag_arg<Token>) &&
           (!mmsg_detail::condition_arg<Token>)
decltype(auto) async_recvmmsg(
    V v, R&& r,
    Token&& t = asio::default_completion_token_t<typename V::executor_type>{}) {
  return mmsg_detail::async_dispatch<mmsg_detail::kind::recv>(
      std::move(v), std::forward<R>(r), 0, asio::transfer_all(),
      std::forward<Token>(t));
}

template <mmsg_detail::mmsg_view V, class R, class F,
          class Token = asio::default_completion_token_t<typename V::executor_type>>
  requires mmsg_detail::message_range<mmsg_detail::kind::recv,
                                      typename V::protocol_type, R> &&
           mmsg_detail::flag_arg<F> && mmsg_detail::token_arg<Token> &&
           (!mmsg_detail::condition_arg<Token>)
decltype(auto) async_recvmmsg(
    V v, R&& r, F f,
    Token&& t = asio::default_completion_token_t<typename V::executor_type>{}) {
  return mmsg_detail::async_dispatch<mmsg_detail::kind::recv>(
      std::move(v), std::forward<R>(r),
      static_cast<asio::socket_base::message_flags>(f), asio::transfer_all(),
      std::forward<Token>(t));
}

template <mmsg_detail::mmsg_view V, class R, class C,
          class Token = asio::default_completion_token_t<typename V::executor_type>>
  requires mmsg_detail::message_range<mmsg_detail::kind::recv,
                                      typename V::protocol_type, R> &&
           mmsg_detail::condition_arg<C> && mmsg_detail::token_arg<Token>
decltype(auto) async_recvmmsg(
    V v, R&& r, C cond,
    Token&& t = asio::default_completion_token_t<typename V::executor_type>{}) {
  return mmsg_detail::async_dispatch<mmsg_detail::kind::recv>(
      std::move(v), std::forward<R>(r), 0, std::move(cond),
      std::forward<Token>(t));
}

template <mmsg_detail::mmsg_view V, class R, class F, class C,
          class Token = asio::default_completion_token_t<typename V::executor_type>>
  requires mmsg_detail::message_range<mmsg_detail::kind::recv,
                                      typename V::protocol_type, R> &&
           mmsg_detail::flag_arg<F> && mmsg_detail::condition_arg<C> &&
           mmsg_detail::token_arg<Token>
decltype(auto) async_recvmmsg(
    V v, R&& r, F f, C cond,
    Token&& t = asio::default_completion_token_t<typename V::executor_type>{}) {
  return mmsg_detail::async_dispatch<mmsg_detail::kind::recv>(
      std::move(v), std::forward<R>(r),
      static_cast<asio::socket_base::message_flags>(f), std::move(cond),
      std::forward<Token>(t));
}


ASIO_INLINE_NAMESPACE_END
} // namespace asio

// Single public mmsg namespace: the algorithm names are re-exported from the
// (possibly versioned) asio namespace into the outer asio::mmsg namespace.
namespace asio::mmsg {

using ::asio::recvmmsg;
using ::asio::async_recvmmsg;
using ::asio::recvmmsg_from;
using ::asio::async_recvmmsg_from;

} // namespace asio::mmsg

#endif
