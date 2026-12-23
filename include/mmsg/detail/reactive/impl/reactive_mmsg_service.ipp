// Copyright (c) 2026-12-20 180185184@qq.com
// SPDX-License-Identifier: BSL-1.0

#ifndef ASIO_MMSG_DETAIL_REACTIVE_IMPL_REACTIVE_MMSG_SERVICE_IPP
#define ASIO_MMSG_DETAIL_REACTIVE_IMPL_REACTIVE_MMSG_SERVICE_IPP

#include <mmsg/detail/reactive/reactive_mmsg_service.hpp>
#include <asio/detail/handler_tracking.hpp>

namespace asio::mmsg::detail {

template <class P>
template <kind K, class M>
N reactive_mmsg_service<P>::some(implementation_type& impl, std::span<M> msgs,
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
void reactive_mmsg_service<P>::async_some(implementation_type& impl,
                                          std::span<M> msgs, F flags,
                                          Handler& handler, const E& io_ex) {
  using op = reactive_mmsg_op<K, M, Handler, E>;

  plan_step step = preflight(flags, msgs.size(), socket_svc_.is_open(impl));
  const bool noop = step.ec || step.limit == 0;

  bool is_continuation =
      ASIO_VERSIONED_NAME(handler_cont_helpers)::is_continuation(handler);
  auto slot = asio::get_associated_cancellation_slot(handler);

  typename op::ptr p = {asio::detail::addressof(handler),
                        op::ptr::allocate(handler), nullptr};
  p.p = new (p.v) op(impl.socket_, msgs.first(step.limit), handler, io_ex);
  p.p->ec_ = step.ec;
  ASIO_HANDLER_CREATION((reactor_.context(), *p.p, "socket", &impl,
                         impl.socket_, async_operation_name<K>()));

  if (!noop) {
#if !defined(ASIO_NO_EXCEPTIONS)
    try
#endif
    {
      arm_cancel<K>(impl, *p.p, slot);
    }
#if !defined(ASIO_NO_EXCEPTIONS)
    catch (...) {
      release_op<op>(p)->destroy();
      throw;
    }
#endif
  }

  start<K>(impl, release_op<op>(p), is_continuation, noop, io_ex);
}

} // namespace asio::mmsg::detail

#endif
