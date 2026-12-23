// Copyright (c) 2026-12-20 180185184@qq.com
// SPDX-License-Identifier: BSL-1.0

#ifndef ASIO_MMSG_IMPL_SRC_HPP
#define ASIO_MMSG_IMPL_SRC_HPP

// Implementation entry for the extension. Include it in one translation
// unit before ordinary Asio headers. The host provides Asio's implementation.

#if !defined(ASIO_SOURCE)
# define ASIO_SOURCE
#endif

#include <mmsg/detail/config.hpp>

#if defined(ASIO_HEADER_ONLY)
# error "mmsg/impl/src.hpp must not be included when ASIO_HEADER_ONLY is defined"
#endif

#include <mmsg/detail/impl/mmsg_ops.ipp>

#endif
