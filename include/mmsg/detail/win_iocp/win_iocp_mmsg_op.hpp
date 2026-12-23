// Copyright (c) 2026-12-20 180185184@qq.com
// SPDX-License-Identifier: BSL-1.0

#ifndef ASIO_MMSG_DETAIL_WIN_IOCP_MMSG_OP_HPP
#define ASIO_MMSG_DETAIL_WIN_IOCP_MMSG_OP_HPP

#include <mmsg/detail/config.hpp>

#if defined(ASIO_MMSG_BACKEND_IOCP)

#include <mmsg/detail/completion.hpp>
#include <mmsg/detail/mmsg_ops.hpp>
#include <asio/detail/fenced_block.hpp>
#include <asio/detail/handler_alloc_helpers.hpp>
#include <asio/detail/handler_work.hpp>
#include <asio/detail/operation.hpp>
#include <asio/detail/socket_ops.hpp>
#include <asio/detail/socket_types.hpp>
#include <span>

namespace asio::mmsg::detail {

namespace SO = asio::detail::socket_ops;

// Windows IOCP primitive. The native operation is already an OVERLAPPED, so
// this class never nests a second one. There are exactly two completion
// sources: ready (whole round resolved during initiation) and slot0 (one
// datagram handed to the kernel after a zero-progress would_block).
template <kind K, class M, class Handler, class E>
class win_iocp_mmsg_op final : public asio::detail::operation {
public:
  using handler_type = Handler;
  using io_executor_type = E;

  enum class phase { ready, slot0 };

  ASIO_DEFINE_HANDLER_PTR(win_iocp_mmsg_op);

  win_iocp_mmsg_op(std::span<M> msgs, SO::weak_cancel_token_type weak,
                   SO::state_type state, Handler& h, const E& ex)
      : asio::detail::operation(&win_iocp_mmsg_op::do_complete),
        msgs_(msgs),
        cancel_token_(weak),
        state_(state),
        handler_(static_cast<Handler&&>(h)),
        work_(handler_, ex) {}

  // Saves a validated batch result (including preflight failures and empty
  // batches) without touching any descriptor.
  void set_ready(outcome r) { ready_ = r; }

  // Switches to slot0: only the first descriptor remains, all other staged
  // results (and any overflow allocation) are dropped.
  void arm_slot0(N capacity) {
    phase_ = phase::slot0;
    msgs_ = msgs_.first(1);
    static_assert(inline_batch_size >= 1);
    (void)results_.reset(1);
    slot0_capacity_ = capacity;
    if constexpr (K == kind::recv_from)
      slot0_addrlen_ = static_cast<int>(results_[0].source().capacity());
  }

  outcome resolve(const EC& raw, N bytes) {
    if (phase_ == phase::ready)
      return ready_;

    EC ec = raw;
    const bool truncated =
        (ec.value() == WSAEMSGSIZE || ec.value() == ERROR_MORE_DATA);

    if constexpr (K == kind::send || K == kind::send_to)
      SO::complete_iocp_send(cancel_token_, ec);
    else if constexpr (K == kind::recv_from)
      SO::complete_iocp_recvfrom(cancel_token_, ec);
    else
      SO::complete_iocp_recv(state_, cancel_token_, slot0_capacity_ == 0, ec,
                             bytes);

    if (ec)
      return {ec, 0};

    auto& slot = results_[0];
    if constexpr (is_receive_v<K>) {
      if (truncated) {
        slot.bytes = slot0_capacity_;
        slot.flags = static_cast<F>(asio::mmsg::message_truncated);
      } else {
        slot.bytes = bytes;
        slot.flags = 0;
      }
      if constexpr (K == kind::recv_from)
        slot.source().resize(static_cast<std::size_t>(slot0_addrlen_));
    } else {
      slot.bytes = bytes;
    }
    return {{}, 1};
  }

  void commit(N k) { results_.commit(msgs_, k); }

  static void do_complete(void* owner, asio::detail::operation* base,
                          const asio::error_code& ec, std::size_t bytes) {
    auto* o = static_cast<win_iocp_mmsg_op*>(base);
    finish_op(o, owner, ec, bytes);
  }

  static void do_immediate(asio::detail::operation* base, bool,
                           const void* io_ex) {
    auto* o = static_cast<win_iocp_mmsg_op*>(base);
    finish_op<delivery::immediate>(o, EC{}, 0, io_ex);
  }

  phase phase_ = phase::ready;
  outcome ready_{};
  std::span<M> msgs_;
  batch_result<K> results_;
  SO::weak_cancel_token_type cancel_token_;
  SO::state_type state_;
  N slot0_capacity_ = 0;
  int slot0_addrlen_ = 0;

  Handler handler_;
  asio::detail::handler_work<Handler, E> work_;
};

} // namespace asio::mmsg::detail

#endif // defined(ASIO_MMSG_BACKEND_IOCP)

#endif
