// Copyright (c) 2026-12-20 180185184@qq.com
// SPDX-License-Identifier: BSL-1.0

#ifndef ASIO_MMSG_DETAIL_COMPOSED_HPP
#define ASIO_MMSG_DETAIL_COMPOSED_HPP

#include <mmsg/detail/config.hpp>
#include <mmsg/detail/message_traits.hpp>
#include <mmsg/detail/socket_service_bridge.hpp>
#include <mmsg/mmsg_socket_view.hpp>

#include <asio/associated_immediate_executor.hpp>
#include <asio/async_result.hpp>
#include <asio/cancellation_state.hpp>
#include <asio/completion_condition.hpp>
#include <asio/detail/base_from_cancellation_state.hpp>
#include <asio/detail/base_from_completion_cond.hpp>
#include <asio/detail/bind_handler.hpp>
#include <asio/detail/handler_cont_helpers.hpp>
#include <asio/detail/non_const_lvalue.hpp>
#include <asio/detail/throw_error.hpp>
#include <asio/error.hpp>
#include <asio/immediate.hpp>
#include <asio/post.hpp>
#include <algorithm>
#include <cstddef>
#include <span>
#include <type_traits>
#include <utility>

namespace asio::mmsg::detail {

// ---- shared progression rules ----

inline std::size_t step_size(std::size_t limit, std::size_t remaining) noexcept {
  return (std::min)((std::min)(limit, remaining), max_batch_size);
}

template <class M>
class batch_cursor {
public:
  explicit batch_cursor(std::span<M> msgs) : remaining_(msgs) {}

  std::span<M> next(std::size_t limit) {
    offered_ = step_size(limit, remaining_.size());
    return remaining_.first(offered_);
  }

  void consume(std::size_t k) {
    if (k > offered_)
      k = offered_;
    remaining_ = remaining_.subspan(k);
    total_ += k;
  }

  std::span<M> remaining() const noexcept { return remaining_; }
  std::size_t total() const noexcept { return total_; }

private:
  std::span<M> remaining_;
  std::size_t total_ = 0;
  std::size_t offered_ = 0;
};

#if defined(ASIO_MMSG_BACKEND_IOCP)
struct round_guard {
  asio::detail::socket_ops::weak_cancel_token_type weak;
};
#else
struct round_guard {};
#endif

struct view_access {
  template <class V>
  static round_guard snapshot(const V& v) {
    round_guard g;
#if defined(ASIO_MMSG_BACKEND_IOCP)
    g.weak = asio::detail::socket_ops::weak_cancel_token_type(
        v.impl_->cancel_token_);
#endif
    (void)v;
    return g;
  }

  template <class V>
  static bool can_continue(const V& v, const round_guard& g) {
    if (!v.service_->is_open(*v.impl_))
      return false;
#if defined(ASIO_MMSG_BACKEND_IOCP)
    if (g.weak.expired())
      return false;
#else
    (void)g;
#endif
    return true;
  }
};

// ---- single-round dispatch to the real view ----

template <kind K, class V, class M>
std::size_t call_some(const V& v, std::span<M> msgs,
                      asio::socket_base::message_flags f, asio::error_code& ec) {
  if constexpr (K == kind::send_to)
    return v.sendmmsg_to_some(msgs, f, ec);
  else if constexpr (K == kind::recv_from)
    return v.recvmmsg_from_some(msgs, f, ec);
  else if constexpr (K == kind::send)
    return v.sendmmsg_some(msgs, f, ec);
  else
    return v.recvmmsg_some(msgs, f, ec);
}

template <kind K, class V, class M, class Token>
decltype(auto) call_async_some(const V& v, std::span<M> msgs,
                               asio::socket_base::message_flags f,
                               Token&& token) {
  if constexpr (K == kind::send_to)
    return v.async_sendmmsg_to_some(msgs, f, std::forward<Token>(token));
  else if constexpr (K == kind::recv_from)
    return v.async_recvmmsg_from_some(msgs, f, std::forward<Token>(token));
  else if constexpr (K == kind::send)
    return v.async_sendmmsg_some(msgs, f, std::forward<Token>(token));
  else
    return v.async_recvmmsg_some(msgs, f, std::forward<Token>(token));
}

// ---- synchronous loop ----

template <kind K, class V, class M, class C>
std::size_t run_batch(V v, std::span<M> msgs, asio::socket_base::message_flags f,
                      C cond, asio::error_code& ec) {
  ec.clear();
  if (f != 0) {
    ec = asio::error::invalid_argument;
    return 0;
  }
  if (msgs.empty())
    return 0;

  batch_cursor<M> cursor(msgs);
  round_guard guard = view_access::snapshot(v);
  bool started = false;

  for (;;) {
    const std::size_t limit = asio::detail::adapt_completion_condition_result(
        cond(ec, cursor.total()));
    std::span<M> part = cursor.next(limit);
    if (part.empty())
      break;
    if (started && !view_access::can_continue(v, guard)) {
      ec = asio::error::operation_aborted;
      return cursor.total();
    }

    std::size_t k = call_some<K>(v, part, f, ec);
    cursor.consume(k);
    started = true;

    if (ec)
      break;
    if (k == 0)
      break;
    if (cursor.remaining().empty())
      break;
  }
  return cursor.total();
}

// ---- asynchronous state machine ----

template <kind K, class V, class M, class C, class Handler>
class batch_op : public asio::detail::base_from_cancellation_state<Handler>,
                 public asio::detail::base_from_completion_cond<C> {
public:
  batch_op(V v, std::span<M> msgs, asio::socket_base::message_flags f, C& cond,
           Handler& h)
      : asio::detail::base_from_cancellation_state<Handler>(
            h, asio::enable_partial_cancellation()),
        asio::detail::base_from_completion_cond<C>(cond),
        view_(v),
        cursor_(msgs),
        flags_(f),
        guard_(view_access::snapshot(view_)),
        handler_(static_cast<Handler&&>(h)) {}

  batch_op(batch_op&& other)
      : asio::detail::base_from_cancellation_state<Handler>(
            static_cast<asio::detail::base_from_cancellation_state<Handler>&&>(
                other)),
        asio::detail::base_from_completion_cond<C>(
            static_cast<asio::detail::base_from_completion_cond<C>&&>(other)),
        view_(std::move(other.view_)),
        cursor_(std::move(other.cursor_)),
        flags_(other.flags_),
        guard_(std::move(other.guard_)),
        first_(other.first_),
        handler_(static_cast<Handler&&>(other.handler_)) {}

  void start() {
    if (flags_ != 0) {
      finish_immediately(asio::error::invalid_argument);
      return;
    }
    if (cursor_.remaining().empty()) {
      finish_immediately({});
      return;
    }
    advance({});
  }

  void advance(asio::error_code ec) {
    std::span<M> part = cursor_.next(
        this->check_for_completion(ec, cursor_.total()));
    if (part.empty()) {
      if (first_)
        finish_immediately(ec);
      else
        finish(ec);
      return;
    }
    if (!first_) {
      if (this->cancelled() != asio::cancellation_type::none) {
        finish(asio::error::operation_aborted);
        return;
      }
      if (!view_access::can_continue(view_, guard_)) {
        finish(asio::error::operation_aborted);
        return;
      }
    }
    V v = view_;
    asio::socket_base::message_flags f = flags_;
    call_async_some<K>(v, part, f, std::move(*this));
  }

  void operator()(asio::error_code ec, std::size_t k) {
    first_ = false;
    cursor_.consume(k);
    if (ec || k == 0 || cursor_.remaining().empty()) {
      finish(ec);
      return;
    }
    if (!uses_default_immediate_v<Handler, typename V::executor_type>) {
      // Inline completion may recurse; break the chain with one post.
      auto ex = view_.get_executor();
      asio::post(ex, asio::detail::bind_handler(std::move(*this)));
      return;
    }
    advance({});
  }

  void operator()() { advance({}); }

  void finish(asio::error_code ec) {
    std::move(handler_)(ec, cursor_.total());
  }

  Handler& handler() noexcept { return handler_; }
  const Handler& handler() const noexcept { return handler_; }
  bool is_first_round() const noexcept { return first_; }

private:
  void finish_immediately(asio::error_code ec) {
    asio::async_immediate(
        view_.get_executor(),
        asio::detail::bind_handler(std::move(handler_), ec, cursor_.total()));
  }

  V view_;
  batch_cursor<M> cursor_;
  asio::socket_base::message_flags flags_;
  round_guard guard_;
  bool first_ = true;
  Handler handler_;
};

template <kind K, class V, class M, class C, class Handler>
bool asio_handler_is_continuation(batch_op<K, V, M, C, Handler>* o) {
  if (o->is_first_round())
    return ASIO_VERSIONED_NAME(handler_cont_helpers)::is_continuation(
        o->handler());
  return true;
}

template <kind K, class V>
class initiate_batch {
public:
  using executor_type = typename V::executor_type;

  explicit initiate_batch(V v) : v_(std::move(v)) {}

  executor_type get_executor() const noexcept { return v_.get_executor(); }

  template <class Handler, class M, class C>
  void operator()(Handler&& h, std::span<M> msgs,
                  asio::socket_base::message_flags f, C&& cond) const {
    asio::detail::non_const_lvalue<Handler> h2(h);
    asio::detail::non_const_lvalue<C> cond2(cond);
    using op_t = batch_op<K, V, M, std::decay_t<C>, std::decay_t<Handler>>;
    op_t op(v_, msgs, f, cond2.value, h2.value);
    op.start();
  }

private:
  V v_;
};

} // namespace asio::mmsg::detail

namespace asio {
ASIO_INLINE_NAMESPACE_BEGIN

// Specialization lives in the same inline namespace as the native primary
// template, so both the versioned and the default configuration find it.
template <template <typename, typename> class Associator,
          ::asio::mmsg::detail::kind K, class V, class M, class C,
          class Handler, class DefaultCandidate>
struct associator<Associator,
                  ::asio::mmsg::detail::batch_op<K, V, M, C, Handler>,
                  DefaultCandidate>
    : Associator<Handler, DefaultCandidate> {
  static typename Associator<Handler, DefaultCandidate>::type get(
      const ::asio::mmsg::detail::batch_op<K, V, M, C, Handler>& h) noexcept {
    return Associator<Handler, DefaultCandidate>::get(h.handler());
  }

  static auto get(
      const ::asio::mmsg::detail::batch_op<K, V, M, C, Handler>& h,
      const DefaultCandidate& c) noexcept
      -> decltype(Associator<Handler, DefaultCandidate>::get(h.handler(), c)) {
    return Associator<Handler, DefaultCandidate>::get(h.handler(), c);
  }
};

ASIO_INLINE_NAMESPACE_END
} // namespace asio

namespace asio::mmsg::detail {

// ---- public algorithm overload helpers ----

template <class V>
struct is_mmsg_view : std::false_type {};

template <class P, class E>
struct is_mmsg_view<basic_mmsg_socket_view<P, E>> : std::true_type {};

template <class V>
concept mmsg_view = is_mmsg_view<std::remove_cvref_t<V>>::value;

template <class T>
concept condition_arg =
    asio::is_completion_condition<std::decay_t<T>>::value;

template <class Token>
concept token_arg =
    asio::completion_token_for<Token, void(asio::error_code, std::size_t)>;

template <kind K, class V, class R>
std::size_t sync_dispatch(V v, R&& r, asio::socket_base::message_flags f,
                          asio::error_code& ec) {
  auto msgs = to_span<K, typename V::protocol_type>(std::forward<R>(r));
  return run_batch<K>(std::move(v), msgs, f, asio::transfer_all(), ec);
}

template <kind K, class V, class R, class C>
std::size_t sync_dispatch(V v, R&& r, asio::socket_base::message_flags f,
                          C cond, asio::error_code& ec) {
  auto msgs = to_span<K, typename V::protocol_type>(std::forward<R>(r));
  return run_batch<K>(std::move(v), msgs, f, std::move(cond), ec);
}

template <kind K, class V, class R, class C>
std::size_t sync_throw(V v, R&& r, asio::socket_base::message_flags f, C cond,
                       const char* name) {
  asio::error_code ec;
  std::size_t n = sync_dispatch<K>(std::move(v), std::forward<R>(r), f,
                                   std::move(cond), ec);
  asio::detail::throw_error(ec, name);
  return n;
}

template <kind K, class V, class R, class C, class Token>
decltype(auto) async_dispatch(V v, R&& r, asio::socket_base::message_flags f,
                              C&& cond, Token&& token) {
  auto msgs = to_span<K, typename V::protocol_type>(std::forward<R>(r));
  return asio::async_initiate<Token, void(asio::error_code, std::size_t)>(
      initiate_batch<K, V>{std::move(v)}, token, msgs, f,
      std::forward<C>(cond));
}

} // namespace asio::mmsg::detail

#endif
