// Copyright (c) 2026-12-20 180185184@qq.com
// SPDX-License-Identifier: BSL-1.0

#ifndef ASIO_MMSG_DETAIL_REACTIVE_MMSG_SERVICE_HPP
#define ASIO_MMSG_DETAIL_REACTIVE_MMSG_SERVICE_HPP

#include <mmsg/detail/config.hpp>

#if defined(ASIO_MMSG_BACKEND_REACTIVE)

#include <mmsg/detail/mmsg_ops.hpp>
#include <mmsg/detail/reactive/reactive_mmsg_op.hpp>
#include <mmsg/detail/socket_service_bridge.hpp>
#include <asio/detail/handler_cont_helpers.hpp>
#include <asio/detail/reactor.hpp>
#include <asio/execution_context.hpp>
#include <asio/associated_cancellation_slot.hpp>
#include <span>

namespace asio::mmsg::detail {

// Per-context coordination service for the Linux/Android epoll backend. It
// owns no socket, queue or thread; it only reuses the native socket service.
template <class P>
class reactive_mmsg_service
    : public asio::detail::execution_context_service_base<
          reactive_mmsg_service<P>> {
public:
  using implementation_type = native_impl<P>;

  explicit reactive_mmsg_service(asio::execution_context& ctx)
      : asio::detail::execution_context_service_base<
            reactive_mmsg_service<P>>(ctx),
        socket_svc_(asio::use_service<native_service<P>>(ctx)),
        reactor_(asio::use_service<asio::detail::reactor>(ctx)) {
    reactor_.init_task();
  }

  void shutdown() override {}

  template <kind K, class M>
  N some(implementation_type& impl, std::span<M> msgs, F flags, EC& ec);

  bool is_open(const implementation_type& impl) const {
    return socket_svc_.is_open(impl);
  }

  template <kind K>
  int op_type() const noexcept {
    return is_receive_v<K> ? asio::detail::reactor::read_op
                           : asio::detail::reactor::write_op;
  }

  template <kind K, class Op, class Slot>
  void arm_cancel(implementation_type& impl, Op& op, Slot& slot) {
    if (!slot.is_connected())
      return;
    op.cancellation_key_ = &slot.template emplace<
        native_start_access::cancellation>(&reactor_, &impl.reactor_data_,
                                           impl.socket_, op_type<K>());
  }

  template <kind K, class Op, class E>
  void start(implementation_type& impl, Op* op, bool continuation, bool noop,
             const E& ex) {
    void (*on_immediate)(asio::detail::operation*, bool, const void*) =
        &Op::do_immediate;
    const void* immediate_arg = &ex;
    if constexpr (uses_default_immediate_v<typename Op::handler_type, E>) {
      on_immediate = &asio::detail::reactor::call_post_immediate_completion;
      immediate_arg = &reactor_;
    }
    (socket_svc_.*native_start_access::start)(
        impl, op_type<K>(), op, continuation, true, noop, false, on_immediate,
        immediate_arg);
  }

  template <kind K, class M, class Handler, class E>
  void async_some(implementation_type& impl, std::span<M> msgs, F flags,
                  Handler& handler, const E& io_ex);

private:
  native_service<P>& socket_svc_;
  asio::detail::reactor& reactor_;
};

} // namespace asio::mmsg::detail

# include <mmsg/detail/reactive/impl/reactive_mmsg_service.ipp>

#endif // defined(ASIO_MMSG_BACKEND_REACTIVE)

#endif
