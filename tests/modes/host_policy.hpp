#ifndef MMSG_TESTS_MODES_HOST_POLICY_HPP
#define MMSG_TESTS_MODES_HOST_POLICY_HPP

#if defined(ASIO_NO_EXCEPTIONS)

# include <asio/detail/throw_exception.hpp>
# include <cstdio>
# include <cstdlib>

namespace asio {
ASIO_INLINE_NAMESPACE_BEGIN
namespace detail {

template <class Exception>
[[noreturn]] void throw_exception(const Exception& e ASIO_SOURCE_LOCATION_PARAM) {
# if defined(ASIO_HAS_BOOST_SOURCE_LOCATION)
  (void)loc;
# endif
  std::fprintf(stderr, "Unexpected Asio exception in noeh host: %s\n", e.what());
  std::abort();
}

} // namespace detail
ASIO_INLINE_NAMESPACE_END
} // namespace asio

#endif

#endif
