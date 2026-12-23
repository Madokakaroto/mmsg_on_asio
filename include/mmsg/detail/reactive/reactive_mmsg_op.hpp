// Copyright (c) 2026-12-20 180185184@qq.com
// SPDX-License-Identifier: BSL-1.0

#ifndef ASIO_MMSG_DETAIL_REACTIVE_MMSG_OP_HPP
#define ASIO_MMSG_DETAIL_REACTIVE_MMSG_OP_HPP

#include <mmsg/detail/config.hpp>

#if defined(ASIO_MMSG_BACKEND_REACTIVE)

#include <mmsg/detail/completion.hpp>
#include <mmsg/detail/mmsg_ops.hpp>
#include <asio/detail/fenced_block.hpp>
#include <asio/detail/handler_alloc_helpers.hpp>
#include <asio/detail/handler_tracking.hpp>
#include <asio/detail/handler_work.hpp>
#include <asio/detail/reactor_op.hpp>
#include <span>

namespace asio::mmsg::detail {

// Handler-independent execution layer: performs one non-blocking batch attempt
// on the reactor and stages results without touching user descriptors.
template <kind K, class M>
class reactive_mmsg_op_base : public asio::detail::reactor_op {
public:
  using results_type = batch_result<K>;
  using func_type = void (*)(void*, asio::detail::operation*,
                             const asio::error_code&, std::size_t);

  reactive_mmsg_op_base(asio::detail::socket_type s, std::span<M> msgs,
                        func_type complete)
      : asio::detail::reactor_op(EC{}, &reactive_mmsg_op_base::do_perform,
                                 complete),
        socket_(s),
        msgs_(msgs) {}

  static asio::detail::reactor_op::status do_perform(
      asio::detail::reactor_op* base) {
    auto* o = static_cast<reactive_mmsg_op_base*>(base);
    small_mmsg_list list;
    outcome res = try_batch<K>(o->socket_, o->msgs_, list, o->results_);
    ASIO_HANDLER_REACTOR_OPERATION((*o, "mmsg_batch", res.ec));
    if (res.count > 0) {
      o->ec_.clear();
      o->bytes_transferred_ = res.count;
      return asio::detail::reactor_op::done;
    }
    if (is_blocked(res.ec)) {
      // Blocked: count 0, not done. The next successful attempt clears ec_.
      o->ec_.clear();
      o->bytes_transferred_ = 0;
      return asio::detail::reactor_op::not_done;
    }
    o->ec_ = res.ec;
    o->bytes_transferred_ = 0;
    return asio::detail::reactor_op::done;
  }

  outcome resolve(const EC&, N) const { return {ec_, bytes_transferred_}; }

  void commit(N k) { results_.commit(msgs_, k); }

  asio::detail::socket_type socket_;
  std::span<M> msgs_;
  batch_result<K> results_;
};

// Handler layer: owns the handler and its work, and splits completion from
// destruction through finish_op.
template <kind K, class M, class Handler, class E>
class reactive_mmsg_op final : public reactive_mmsg_op_base<K, M> {
public:
  using base_type = reactive_mmsg_op_base<K, M>;
  using handler_type = Handler;
  using io_executor_type = E;

  ASIO_DEFINE_HANDLER_PTR(reactive_mmsg_op);

  reactive_mmsg_op(asio::detail::socket_type s, std::span<M> msgs, Handler& h,
                   const E& ex)
      : base_type(s, msgs, &reactive_mmsg_op::do_complete),
        handler_(static_cast<Handler&&>(h)),
        work_(handler_, ex) {}

  static void do_complete(void* owner, asio::detail::operation* base,
                          const asio::error_code& ec, std::size_t bytes) {
    auto* o = static_cast<reactive_mmsg_op*>(base);
    finish_op(o, owner, ec, bytes);
  }

  static void do_immediate(asio::detail::operation* base, bool,
                           const void* io_ex) {
    auto* o = static_cast<reactive_mmsg_op*>(base);
    finish_op<delivery::immediate>(o, EC{}, 0, io_ex);
  }

  Handler handler_;
  asio::detail::handler_work<Handler, E> work_;
};

} // namespace asio::mmsg::detail

#endif // defined(ASIO_MMSG_BACKEND_REACTIVE)

#endif
