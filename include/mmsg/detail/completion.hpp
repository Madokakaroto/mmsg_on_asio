// Copyright (c) 2026-12-20 180185184@qq.com
// SPDX-License-Identifier: BSL-1.0

#ifndef ASIO_MMSG_DETAIL_COMPLETION_HPP
#define ASIO_MMSG_DETAIL_COMPLETION_HPP

#include <mmsg/detail/batch_result.hpp>
#include <asio/associated_immediate_executor.hpp>
#include <asio/detail/bind_handler.hpp>
#include <asio/detail/fenced_block.hpp>
#include <asio/detail/handler_alloc_helpers.hpp>
#include <asio/detail/handler_tracking.hpp>
#include <asio/detail/handler_work.hpp>
#include <asio/detail/memory.hpp>
#include <asio/detail/operation.hpp>
#include <asio/error.hpp>
#include <memory>
#include <type_traits>

namespace asio::mmsg::detail {

// True when Handler does not customize associated_immediate_executor for E.
// Mirrors the two reactive_socket_service_base::start_op overloads.
template <class Handler, class E>
inline constexpr bool uses_default_immediate_v = requires {
  typename asio::associated_immediate_executor<Handler, E>::
      asio_associated_immediate_executor_is_unspecialised;
};

// Hands the allocated op to whoever will own it unconditionally: clears the
// pointer fields without running the destructor and returns the raw op.
template <class Op>
Op* release_op(typename Op::ptr& p) noexcept {
  Op* raw = p.p;
  p.p = nullptr;
  p.v = nullptr;
  return raw;
}

enum class delivery { abandon, normal, immediate };

// One-shot completion sequence shared by both backends.
//  - abandon: owner == nullptr; only releases the op and handler. Never calls
//    resolve/commit or touches user storage.
//  - normal: resolves, commits a successful prefix, moves the handler into a
//    local binder, releases the op, then dispatches through handler_work.
//  - immediate: same, but dispatches through immediate_handler_work using the
//    still-valid io_ex pointer.
template <delivery Mode, class Op>
void finish_op(Op* o, const EC& ec, N bytes, const void* io_ex = nullptr) {
  using handler_type = typename Op::handler_type;

  ASIO_HANDLER_COMPLETION((*o));
  typename Op::ptr p{asio::detail::addressof(o->handler_), o, o};

  // Take ownership of the op's outstanding work before releasing the op. The
  // work must outlive the local handler copy (and the op deallocation), so it
  // is declared before every other local in this function.
  auto w(static_cast<asio::detail::handler_work<
              handler_type, typename Op::io_executor_type>&&>(o->work_));

  if constexpr (Mode == delivery::abandon) {
    // Move the handler into a local object so it outlives the op deallocation.
    handler_type local(static_cast<handler_type&&>(o->handler_));
    p.h = asio::detail::addressof(local);
    p.reset();
  } else {
    outcome r = o->resolve(ec, bytes);
    ASIO_ERROR_LOCATION(r.ec);
    if (!r.ec && r.count > 0)
      o->commit(r.count);

    asio::detail::binder2<handler_type, EC, N> b(o->handler_, r.ec, r.count);
    p.h = asio::detail::addressof(b.handler_);

    if constexpr (Mode == delivery::normal) {
      p.reset();

      asio::detail::fenced_block block(asio::detail::fenced_block::half);
      ASIO_HANDLER_INVOCATION_BEGIN((b.arg1_, b.arg2_));
      w.complete(b, b.handler_);
      ASIO_HANDLER_INVOCATION_END;
    } else {
      asio::detail::immediate_handler_work<handler_type,
                                           typename Op::io_executor_type>
          iw(static_cast<asio::detail::handler_work<
                 handler_type, typename Op::io_executor_type>&&>(w));
      p.reset();

      ASIO_HANDLER_INVOCATION_BEGIN((b.arg1_, b.arg2_));
      iw.complete(b, b.handler_, io_ex);
      ASIO_HANDLER_INVOCATION_END;
    }
  }
}

template <class Op>
void finish_op(Op* o, void* owner, const EC& ec, N bytes) {
  if (owner)
    finish_op<delivery::normal>(o, ec, bytes);
  else
    finish_op<delivery::abandon>(o, ec, bytes);
}

} // namespace asio::mmsg::detail

#endif
