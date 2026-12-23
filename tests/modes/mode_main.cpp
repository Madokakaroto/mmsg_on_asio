#include "host_policy.hpp"
#include <mmsg/mmsg.hpp>
#include <cstdio>

#if defined(ASIO_SOURCE)
# error "The mode consumer must not define ASIO_SOURCE"
#endif

#if defined(MMSG_TEST_MODE_H)
# if !defined(ASIO_HEADER_ONLY) || defined(ASIO_SEPARATE_COMPILATION) || \
     defined(ASIO_DYN_LINK)
#  error "Header-only mode requires ASIO_HEADER_ONLY and no compiled-mode flags"
# endif
constexpr char mode = 'H';
#elif defined(MMSG_TEST_MODE_S)
# if defined(ASIO_HEADER_ONLY) || !defined(ASIO_SEPARATE_COMPILATION) || \
     defined(ASIO_DYN_LINK)
#  error "Separate mode requires ASIO_SEPARATE_COMPILATION alone"
# endif
constexpr char mode = 'S';
#elif defined(MMSG_TEST_MODE_D)
# if defined(ASIO_HEADER_ONLY) || defined(ASIO_SEPARATE_COMPILATION) || \
     !defined(ASIO_DYN_LINK)
#  error "Dynamic mode requires ASIO_DYN_LINK alone"
# endif
constexpr char mode = 'D';
#else
# error "The consumer has no expected Asio mode"
#endif

#if defined(MMSG_TEST_NO_EXCEPTIONS)
# if !defined(ASIO_NO_EXCEPTIONS) || defined(_CPPUNWIND) || \
     defined(__cpp_exceptions) || defined(__EXCEPTIONS)
#  error "The noeh mode requires ASIO_NO_EXCEPTIONS and compiler exceptions off"
# endif
#else
# if defined(ASIO_NO_EXCEPTIONS) || (!defined(_CPPUNWIND) && \
     !defined(__cpp_exceptions) && !defined(__EXCEPTIONS))
#  error "The eh mode requires Asio and compiler exceptions enabled"
# endif
#endif

namespace mode_test {

bool run_sync();
bool run_callback();
bool run_error();
bool run_await();
bool run_cancel();

} // namespace mode_test

int main() {
#if defined(ASIO_NO_EXCEPTIONS)
  std::printf("mode=%c exceptions=off\n", mode);
#else
  std::printf("mode=%c exceptions=on\n", mode);
#endif
  return mode_test::run_sync() && mode_test::run_callback() &&
         mode_test::run_error() && mode_test::run_await() &&
         mode_test::run_cancel() ? 0 : 1;
}
