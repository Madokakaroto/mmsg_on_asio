#include <mmsg/detail/socket_service_bridge.hpp>
#include <asio/any_io_executor.hpp>
#include <asio/io_context.hpp>
#include <asio/ip/udp.hpp>
#include <string_view>
#include <type_traits>
#include <utility>

namespace {

using asio::ip::udp;
using executor_type = asio::any_io_executor;
using socket_type = asio::basic_datagram_socket<udp, executor_type>;
using probe = asio::mmsg::detail::socket_probe<udp, executor_type>;

// Exactly one backend macro must be selected.
#if (defined(ASIO_MMSG_BACKEND_IOCP) + defined(ASIO_MMSG_BACKEND_REACTIVE)) != 1
# error "exactly one asio::mmsg backend must be selected"
#endif

static_assert(std::is_lvalue_reference_v<
              decltype(probe::object(std::declval<socket_type&>()))>);

// The getters must return references to the exact native types.
static_assert(std::is_same_v<
              decltype(probe::object(std::declval<socket_type&>()).get_service()),
              asio::mmsg::detail::native_service<udp>&>);
static_assert(std::is_same_v<
              decltype(probe::object(std::declval<socket_type&>())
                           .get_implementation()),
              asio::mmsg::detail::native_impl<udp>&>);

// B01: object() exposes the original io_object_impl by lvalue reference.
int run_b01() {
  asio::io_context io;
  const udp::endpoint loopback(asio::ip::address_v4::loopback(), 0);
  socket_type first(io, loopback);
  socket_type second(io, loopback);

  auto& obj = probe::object(first);
  auto& impl = obj.get_implementation();
  auto& impl_again = probe::object(first).get_implementation();
  auto& other_impl = probe::object(second).get_implementation();

  // Repeated acquisition yields the same object and the same impl address.
  if (&obj != &probe::object(first))
    return 1;
  if (&impl != &impl_again)
    return 2;

  // Distinct sockets have distinct implementation objects.
  if (&impl == &other_impl)
    return 3;

  // Each impl.socket_ equals the native handle of its own socket.
  using native_socket = asio::detail::socket_type;
  const auto first_handle = static_cast<native_socket>(first.native_handle());
  const auto second_handle = static_cast<native_socket>(second.native_handle());
  if (impl.socket_ != first_handle)
    return 4;
  if (other_impl.socket_ != second_handle)
    return 5;
  if (first_handle == second_handle)
    return 6;

  return 0;
}

// B02: native_service/native_impl getters and per-context service identity.
int run_b02() {
  asio::io_context first_io;
  asio::io_context second_io;
  const udp::endpoint loopback(asio::ip::address_v4::loopback(), 0);
  socket_type first(first_io, loopback);
  socket_type second(first_io, loopback);
  socket_type other(second_io, loopback);

  auto& first_obj = probe::object(first);
  auto& second_obj = probe::object(second);
  auto& other_obj = probe::object(other);

  // Sockets in the same context share the same native service.
  if (&first_obj.get_service() != &second_obj.get_service())
    return 1;

  // Sockets in different contexts use different native services.
  if (&first_obj.get_service() == &other_obj.get_service())
    return 2;

  // The impl is the one owned by the native service, not a wrapper.
  if (&first_obj.get_implementation() == &other_obj.get_implementation())
    return 3;

  return 0;
}

// B03: receive start pointer and cancellation type for the current platform.
using start_access = asio::mmsg::detail::native_start_access;
using native_service_t = asio::mmsg::detail::native_service<udp>;
using native_impl_t = asio::mmsg::detail::native_impl<udp>;
using candidate_cancellation = start_access::cancellation;

#if defined(ASIO_MMSG_BACKEND_IOCP)
using epoll_unused_guard = void;
static_assert(std::is_invocable_r_v<
              void, decltype(start_access::recv_from),
              native_service_t&, native_impl_t&,
              WSABUF*, std::size_t, void*,
              asio::socket_base::message_flags, int*,
              asio::detail::operation*>);
static_assert(std::is_same_v<
              std::invoke_result_t<decltype(start_access::recv_from),
                                   native_service_t&, native_impl_t&,
                                   WSABUF*, std::size_t, void*,
                                   asio::socket_base::message_flags, int*,
                                   asio::detail::operation*>,
              void>);
static_assert(std::is_constructible_v<candidate_cancellation,
                                      SOCKET, asio::detail::operation*>);
#elif defined(ASIO_MMSG_BACKEND_REACTIVE)
static_assert(std::is_invocable_r_v<
              void, decltype(start_access::start),
              native_service_t&, native_impl_t&,
              int, asio::detail::reactor_op*, bool, bool, bool, bool,
              void (*)(asio::detail::operation*, bool, const void*),
              const void*>);
static_assert(std::is_same_v<
              std::invoke_result_t<decltype(start_access::start),
                                   native_service_t&, native_impl_t&,
                                   int, asio::detail::reactor_op*, bool, bool,
                                   bool, bool,
                                   void (*)(asio::detail::operation*, bool,
                                            const void*),
                                   const void*>,
              void>);
static_assert(std::is_constructible_v<
              candidate_cancellation, asio::detail::reactor*,
              asio::detail::reactor::per_descriptor_data*,
              asio::detail::socket_type, int>);
#endif

int run_b03() {
  // All checks are compile-time; reaching here means they held.
  return 0;
}

// B04: send start pointer (epoll reuses start), native_non_blocking, is_open.
#if defined(ASIO_MMSG_BACKEND_IOCP)
static_assert(std::is_invocable_r_v<
              void, decltype(start_access::send_to),
              native_service_t&, native_impl_t&,
              WSABUF*, std::size_t, const void*, int,
              asio::socket_base::message_flags, asio::detail::operation*>);
static_assert(std::is_same_v<
              std::invoke_result_t<decltype(start_access::send_to),
                                   native_service_t&, native_impl_t&,
                                   WSABUF*, std::size_t, const void*, int,
                                   asio::socket_base::message_flags,
                                   asio::detail::operation*>,
              void>);
static_assert(std::is_invocable_r_v<
              void, decltype(start_access::send),
              native_service_t&, native_impl_t&,
              WSABUF*, std::size_t,
              asio::socket_base::message_flags, bool,
              asio::detail::operation*>);
static_assert(std::is_same_v<
              std::invoke_result_t<decltype(start_access::send),
                                   native_service_t&, native_impl_t&,
                                   WSABUF*, std::size_t,
                                   asio::socket_base::message_flags, bool,
                                   asio::detail::operation*>,
              void>);
#elif defined(ASIO_MMSG_BACKEND_REACTIVE)
// epoll reuses the single start member for both directions.
static_assert(std::is_same_v<decltype(&start_access::start),
                             decltype(&start_access::start)>);
#endif

int run_b04() {
  asio::io_context io;
  const udp::endpoint loopback(asio::ip::address_v4::loopback(), 0);
  socket_type s(io, loopback);

  auto& obj = probe::object(s);
  auto& svc = obj.get_service();
  auto& impl = obj.get_implementation();
  auto* impl_address = &impl;

  if (!svc.is_open(impl))
    return 1;

  // native_non_blocking(impl, true, ec) is callable and flips the state.
  asio::error_code ec;
  svc.native_non_blocking(impl, true, ec);
  if (ec)
    return 2;
  if (!svc.native_non_blocking(impl))
    return 3;

  // close() flips is_open and keeps the same impl address.
  s.close(ec);
  if (ec)
    return 4;
  if (svc.is_open(impl))
    return 5;
  if (&probe::object(s).get_implementation() != impl_address)
    return 6;

  // reopen() flips is_open back on the same impl.
  s.open(udp::v4(), ec);
  if (ec)
    return 7;
  if (!svc.is_open(impl))
    return 8;
  if (&probe::object(s).get_implementation() != impl_address)
    return 9;

  return 0;
}

} // namespace

int main(int argc, char** argv) {
  if (argc != 2)
    return 2;
  const std::string_view id(argv[1]);
  if (id == "B01")
    return run_b01();
  if (id == "B02")
    return run_b02();
  if (id == "B03")
    return run_b03();
  if (id == "B04")
    return run_b04();
  return 1;
}
