#ifndef ASIO_MMSG_IMPL_SRC_HPP
#define ASIO_MMSG_IMPL_SRC_HPP

// Separate-compilation implementation entry: include this from exactly one
// translation unit, with ASIO_SEPARATE_COMPILATION defined consistently across
// all translation units.

#include <asio/detail/config.hpp>

#if defined(ASIO_HEADER_ONLY)
# error "mmsg/impl/src.hpp must not be included when ASIO_HEADER_ONLY is defined"
#endif

#include <asio/impl/src.hpp>
#include <mmsg/mmsg.hpp>
#include <mmsg/detail/impl/mmsg_ops.ipp>

#endif
