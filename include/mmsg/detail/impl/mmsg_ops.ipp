// Copyright (c) 2026-12-20 180185184@qq.com
// SPDX-License-Identifier: BSL-1.0

#ifndef ASIO_MMSG_DETAIL_IMPL_MMSG_OPS_IPP
#define ASIO_MMSG_DETAIL_IMPL_MMSG_OPS_IPP

#if defined(ASIO_MMSG_BACKEND_REACTIVE)

#include <mmsg/detail/mmsg_ops.hpp>
#include <cerrno>

namespace asio::mmsg::detail {

// One ::sendmmsg / ::recvmmsg call with MSG_DONTWAIT. Negative results store
// errno immediately; EINTR is retried. A blocking result maps to would_block.
ASIO_DECL outcome posix_batch(asio::detail::socket_type s, bool receive,
                              ::mmsghdr* h, unsigned n) {
  for (;;) {
    int ret;
    if (receive)
      ret = ::recvmmsg(s, h, n, MSG_DONTWAIT, nullptr);
    else
      ret = ::sendmmsg(s, h, n, MSG_DONTWAIT);

    if (ret >= 0)
      return posix_nonnegative(ret, n);

    const int err = errno;
    if (err == EINTR)
      continue;
    if (err == EAGAIN || err == EWOULDBLOCK)
      return {asio::error::would_block, 0};
    return {EC(err, asio::error::get_system_category()), 0};
  }
}

} // namespace asio::mmsg::detail

#endif // defined(ASIO_MMSG_BACKEND_REACTIVE)

#endif
