// Copyright (c) 2026-12-20 180185184@qq.com
// SPDX-License-Identifier: BSL-1.0

#ifndef ASIO_MMSG_DETAIL_WIN_IOCP_MMSG_SERVICE_HPP
#define ASIO_MMSG_DETAIL_WIN_IOCP_MMSG_SERVICE_HPP

#include <mmsg/detail/config.hpp>

#if defined(ASIO_MMSG_BACKEND_IOCP)

#include <mmsg/detail/mmsg_ops.hpp>
#include <mmsg/detail/socket_service_bridge.hpp>
#include <mmsg/detail/win_iocp/win_iocp_mmsg_op.hpp>
#include <asio/associated_cancellation_slot.hpp>
#include <asio/detail/handler_cont_helpers.hpp>
#include <asio/detail/win_iocp_io_context.hpp>
#include <asio/execution_context.hpp>
#include <span>

namespace asio::mmsg::detail {

// Per-context coordination service for the Windows IOCP backend. It owns no
// socket, queue or thread; it only reuses the native socket service.
template <class P>
class win_iocp_mmsg_service
    : public asio::detail::execution_context_service_base<
          win_iocp_mmsg_service<P>> {
public:
  using implementation_type = native_impl<P>;

  explicit win_iocp_mmsg_service(asio::execution_context& ctx)
      : asio::detail::execution_context_service_base<
            win_iocp_mmsg_service<P>>(ctx),
        socket_svc_(asio::use_service<native_service<P>>(ctx)),
        iocp_(asio::use_service<asio::detail::win_iocp_io_context>(ctx)) {}

  void shutdown() override {}

  template <kind K, class M>
  N some(implementation_type& impl, std::span<M> msgs, F flags, EC& ec);

  bool is_open(const implementation_type& impl) const {
    return socket_svc_.is_open(impl);
  }

  template <class Op, class E>
  void deliver_ready(Op* op, bool continuation, const E& ex) {
    if constexpr (uses_default_immediate_v<typename Op::handler_type, E>) {
      iocp_.post_immediate_completion(op, continuation);
    } else {
      Op::do_immediate(op, continuation, &ex);
    }
  }

  template <class Op, class Slot>
  asio::detail::operation* cancel_target(implementation_type& impl, Op* op,
                                         Slot& slot) {
    if (!slot.is_connected())
      return op;
    return &slot.template emplace<native_start_access::cancellation>(
        impl.socket_, op);
  }

  template <kind K, class Op>
  void submit_slot0(implementation_type& impl, Op& op, small_mmsg_list& list,
                    asio::detail::operation* target) {
    WSABUF* b = list.first(0);
    const DWORD n = static_cast<DWORD>(list.layout[0].segments);
    if constexpr (K == kind::send_to) {
      auto& dst = op.msgs_[0].destination;
      (socket_svc_.*native_start_access::send_to)(
          impl, b, n, dst.data(), static_cast<int>(dst.size()), 0, target);
    } else if constexpr (K == kind::recv_from) {
      auto& src = op.results_[0].source();
      (socket_svc_.*native_start_access::recv_from)(
          impl, b, n, src.data(), 0, &op.slot0_addrlen_, target);
    } else if constexpr (K == kind::send) {
      (socket_svc_.*native_start_access::send)(impl, b, n, 0, false, target);
    } else {
      (socket_svc_.*native_start_access::recv)(impl, b, n, 0, false, target);
    }
  }

  template <kind K, class M, class Handler, class E>
  void async_some(implementation_type& impl, std::span<M> msgs, F flags,
                  Handler& handler, const E& io_ex);

private:
  native_service<P>& socket_svc_;
  asio::detail::win_iocp_io_context& iocp_;
};

} // namespace asio::mmsg::detail

# include <mmsg/detail/win_iocp/impl/win_iocp_mmsg_service.ipp>

#endif // defined(ASIO_MMSG_BACKEND_IOCP)

#endif
