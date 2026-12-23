// Copyright (c) 2026-12-20 180185184@qq.com
// SPDX-License-Identifier: BSL-1.0

#ifndef ASIO_MMSG_DETAIL_WIN_IOCP_IMPL_WIN_IOCP_MMSG_SERVICE_IPP
#define ASIO_MMSG_DETAIL_WIN_IOCP_IMPL_WIN_IOCP_MMSG_SERVICE_IPP

#include <mmsg/detail/win_iocp/win_iocp_mmsg_service.hpp>
#include <asio/detail/handler_tracking.hpp>

namespace asio::mmsg::detail {

template <class P>
template <kind K, class M>
N win_iocp_mmsg_service<P>::some(implementation_type& impl, std::span<M> msgs,
                                 F flags, EC& ec) {
  plan_step step = preflight(flags, msgs.size(), socket_svc_.is_open(impl));
  if (step.ec || step.limit == 0) {
    ec = step.ec;
    return 0;
  }
  return sync_some<K>(socket_svc_, impl, msgs.first(step.limit), ec);
}

template <class P>
template <kind K, class M, class Handler, class E>
void win_iocp_mmsg_service<P>::async_some(implementation_type& impl,
                                          std::span<M> msgs, F flags,
                                          Handler& handler, const E& io_ex) {
  using op = win_iocp_mmsg_op<K, M, Handler, E>;

  plan_step step = preflight(flags, msgs.size(), socket_svc_.is_open(impl));
  const bool noop = step.ec || step.limit == 0;

  bool is_continuation =
      ASIO_VERSIONED_NAME(handler_cont_helpers)::is_continuation(handler);
  auto slot = asio::get_associated_cancellation_slot(handler);

  // Allocate the op before any datagram progress.
  typename op::ptr p = {asio::detail::addressof(handler),
                        op::ptr::allocate(handler), nullptr};
  p.p = new (p.v) op(msgs.first(step.limit), SO::weak_cancel_token_type(
                                                 impl.cancel_token_),
                     impl.state_, handler, io_ex);
  ASIO_HANDLER_CREATION((this->context(), *p.p, "socket", &impl,
                         impl.socket_, async_operation_name<K>()));

  if (noop) {
    p.p->set_ready({step.ec, 0});
    deliver_ready(release_op<op>(p), is_continuation, io_ex);
    return;
  }

  EC ensure_ec;
  ensure_native(socket_svc_, impl, ensure_ec);
  if (ensure_ec) {
    p.p->set_ready({ensure_ec, 0});
    deliver_ready(release_op<op>(p), is_continuation, io_ex);
    return;
  }

  small_mmsg_list list;
  outcome r =
      try_batch<K>(impl.socket_, msgs.first(step.limit), list, p.p->results_);
  if (r.count > 0 || !is_blocked(r.ec)) {
    p.p->set_ready(r);
    deliver_ready(release_op<op>(p), is_continuation, io_ex);
    return;
  }

  // Zero-progress would_block: switch to slot0 and hand one datagram to the
  // kernel through the native start_*_op entry.
  p.p->arm_slot0(list.layout[0].capacity);
  asio::detail::operation* target = nullptr;
#if !defined(ASIO_NO_EXCEPTIONS)
  try
#endif
  {
    target = cancel_target(impl, p.p, slot);
  }
#if !defined(ASIO_NO_EXCEPTIONS)
  catch (...) {
    release_op<op>(p)->destroy();
    throw;
  }
#endif
  op* raw = release_op<op>(p);
  submit_slot0<K>(impl, *raw, list, target);
}

} // namespace asio::mmsg::detail

#endif
