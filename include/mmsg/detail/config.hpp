// Copyright (c) 2026-12-20 180185184@qq.com
// SPDX-License-Identifier: BSL-1.0

#ifndef ASIO_MMSG_DETAIL_CONFIG_HPP
#define ASIO_MMSG_DETAIL_CONFIG_HPP

#include <asio/detail/config.hpp>
#include <asio/version.hpp>

#if ASIO_VERSION < 103802
# error "asio::mmsg requires standalone Asio 1.38.2 or newer."
#elif ASIO_VERSION > 103802 && !defined(ASIO_MMSG_ALLOW_UNVALIDATED_ASIO)
# error "asio::mmsg is validated with standalone Asio 1.38.2. Define ASIO_MMSG_ALLOW_UNVALIDATED_ASIO to try a newer version."
#endif

#if defined(ASIO_WINDOWS_RUNTIME)
# error "asio::mmsg does not support Windows Runtime sockets."
#elif defined(_WIN32) || defined(__CYGWIN__)
# if !defined(ASIO_HAS_IOCP)
#  error "asio::mmsg on Windows requires IOCP."
# endif
# if !defined(_WIN32_WINNT) || _WIN32_WINNT < 0x0600
#  error "asio::mmsg requires CancelIoEx (Windows Vista or later)."
# endif
# define ASIO_MMSG_BACKEND_IOCP 1
#elif defined(__linux__) || defined(__ANDROID__)
# if !defined(ASIO_HAS_EPOLL) || defined(ASIO_HAS_IO_URING_AS_DEFAULT)
#  error "asio::mmsg on Linux and Android requires the epoll reactor."
# endif
# define ASIO_MMSG_BACKEND_REACTIVE 1
#else
# error "Unsupported platform for asio::mmsg."
#endif

#if defined(ASIO_MMSG_BACKEND_IOCP) && defined(ASIO_MMSG_BACKEND_REACTIVE)
# error "asio::mmsg must select exactly one backend."
#endif

#endif
