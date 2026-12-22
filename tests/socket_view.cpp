#include <mmsg/mmsg.hpp>
#include <mmsg/detail/socket_service_bridge.hpp>
#include <asio/any_io_executor.hpp>
#include <asio/buffer.hpp>
#include <asio/generic/datagram_protocol.hpp>
#include <asio/io_context.hpp>
#include <asio/ip/udp.hpp>
#include <asio/use_awaitable.hpp>
#include <array>
#include <string_view>
#include <type_traits>
#include <utility>
#include <vector>

namespace {

using asio::ip::udp;
using asio::mmsg::basic_mmsg_socket_view;
using asio::mmsg::udp_mmsg_view;
using socket_t = asio::basic_datagram_socket<udp, asio::any_io_executor>;
using probe = asio::mmsg::detail::socket_probe<udp, asio::any_io_executor>;

// V01: the active service is per-context and stays alive while sockets exist.
int run_v01() {
  using service_t = asio::mmsg::detail::active_service<udp>;

  asio::io_context io1;
  asio::io_context io2;
  const udp::endpoint loopback(asio::ip::address_v4::loopback(), 0);
  socket_t s1(io1, loopback);
  socket_t s2(io1, loopback);
  socket_t s3(io2, loopback);

  service_t& a = asio::use_service<service_t>(io1);
  service_t& b = asio::use_service<service_t>(io1);
  service_t& c = asio::use_service<service_t>(io2);
  if (&a != &b)
    return 1;
  if (&a == &c)
    return 2;

  // Destroy the other context; the current socket still works natively.
  {
    asio::io_context io2_local;
    socket_t other(io2_local, loopback);
    (void)other;
  }
  std::array<char, 4> payload{'p', 'i', 'n', 'g'};
  std::array<char, 4> storage{};
  s1.send_to(asio::buffer(payload), s2.local_endpoint());
  udp::endpoint from;
  if (s2.receive_from(asio::buffer(storage), from) != payload.size())
    return 3;
  if (storage != payload)
    return 4;
  if (&asio::use_service<service_t>(io1) != &a)
    return 5;
  (void)s3;
  return 0;
}

// V02: some<send_to>/some<recv_from> through the original impl.
int run_v02() {
  asio::io_context io;
  const udp::endpoint loopback(asio::ip::address_v4::loopback(), 0);
  socket_t sender(io, loopback);
  socket_t receiver(io, loopback);

  using service_t = asio::mmsg::detail::active_service<udp>;
  auto& svc = asio::use_service<service_t>(io);
  auto& sender_impl = probe::object(sender).get_implementation();
  auto& receiver_impl = probe::object(receiver).get_implementation();

  using sdesc = asio::mmsg::send_to_message<udp::endpoint>;
  using rdesc = asio::mmsg::recv_from_message<udp::endpoint>;
  std::array<char, 3> payload{'a', 'b', 'c'};
  std::array<char, 8> storage{};
  std::array<sdesc, 1> sends{};
  sends[0].buffers = asio::buffer(payload);
  sends[0].destination = receiver.local_endpoint();
  std::array<rdesc, 1> recvs{};
  recvs[0].buffers = asio::buffer(storage);

  receiver.non_blocking(true);
  asio::error_code ec = asio::error::invalid_argument;
  auto n = svc.some<asio::mmsg::detail::kind::send_to>(
      sender_impl, std::span<sdesc>(sends), 0, ec);
  if (ec || n != 1)
    return 1;
  if (sends[0].bytes_transferred != 3)
    return 2;

  ec = asio::error::invalid_argument;
  auto m = svc.some<asio::mmsg::detail::kind::recv_from>(
      receiver_impl, std::span<rdesc>(recvs), 0, ec);
  if (ec || m != 1)
    return 3;
  if (recvs[0].bytes_transferred != 3)
    return 4;
  if (recvs[0].source != sender.local_endpoint())
    return 5;
  if (std::string_view(storage.data(), 3) != "abc")
    return 6;

  return 0;
}

// V03: view construction, copy, deduction, get_executor and umbrella header.
int run_v03() {
  static_assert(!std::is_constructible_v<udp_mmsg_view, socket_t&&>);
  static_assert(!std::is_constructible_v<udp_mmsg_view, const socket_t&>);
  static_assert(!std::is_constructible_v<
                udp_mmsg_view,
                asio::generic::datagram_protocol::socket&>);

  asio::io_context io;
  const udp::endpoint loopback(asio::ip::address_v4::loopback(), 0);
  socket_t s(io, loopback);

  // Deduction guide from the socket type.
  static_assert(std::is_same_v<decltype(udp_mmsg_view(s)), udp_mmsg_view>);
  auto v = udp_mmsg_view(s);
  static_assert(std::is_same_v<decltype(v), udp_mmsg_view>);

  if (v.get_executor() != s.get_executor())
    return 1;

  auto copied = v;
  if (copied.get_executor() != s.get_executor())
    return 2;

  {
    auto scoped = udp_mmsg_view(s);
    (void)scoped;
  }
  // Destroying all views leaves the socket open and usable.
  if (!s.is_open())
    return 3;
  std::array<char, 3> payload{'x', 'y', 'z'};
  std::array<char, 3> storage{};
  socket_t peer(io, loopback);
  s.send_to(asio::buffer(payload), peer.local_endpoint());
  udp::endpoint from;
  if (peer.receive_from(asio::buffer(storage), from) != 3)
    return 4;
  if (storage != payload)
    return 5;

  return 0;
}

// V04: rebind_executor and converting constructor with as_default_on.
int run_v04() {
  asio::io_context io;
  const udp::endpoint loopback(asio::ip::address_v4::loopback(), 0);
  socket_t s(io, loopback);

  using default_awaitable_view =
      asio::use_awaitable_t<>::as_default_on_t<udp_mmsg_view>;
  auto adapted = asio::use_awaitable_t<>::as_default_on(udp_mmsg_view(s));
  static_assert(std::is_same_v<decltype(adapted), default_awaitable_view>);
  if (adapted.get_executor() != s.get_executor())
    return 1;
  if (!s.is_open())
    return 2;

  // The default executor's default completion token changed accordingly.
  using executor_type = default_awaitable_view::executor_type;
  using token_type = asio::default_completion_token_t<executor_type>;
  static_assert(std::is_same_v<token_type, asio::use_awaitable_t<>> ||
                std::is_same_v<token_type, asio::use_awaitable_t<>::executor_with_default<
                                               asio::any_io_executor>>);

  // Converting construction copies the two pointers without touching the
  // socket.
  udp_mmsg_view base(s);
  basic_mmsg_socket_view<udp, asio::any_io_executor> converted(base);
  if (converted.get_executor() != base.get_executor())
    return 3;

  return 0;
}

// V05: sync sendmmsg_to_some (four overloads): two packets to two ports,
// non-zero flags reported precisely with an empty peer queue.
int run_v05() {
  asio::io_context io;
  const udp::endpoint loopback(asio::ip::address_v4::loopback(), 0);
  socket_t sender(io, loopback);
  socket_t recv1(io, loopback);
  socket_t recv2(io, loopback);
  udp_mmsg_view view(sender);

  using sdesc = asio::mmsg::send_to_message<udp::endpoint>;
  std::array<char, 3> p1{'o', 'n', 'e'};
  std::array<char, 3> p2{'t', 'w', 'o'};
  std::array<sdesc, 2> msgs{};
  msgs[0].buffers = asio::buffer(p1);
  msgs[0].destination = recv1.local_endpoint();
  msgs[1].buffers = asio::buffer(p2);
  msgs[1].destination = recv2.local_endpoint();

  // (flags, ec) overload
  asio::error_code ec = asio::error::invalid_argument;
  auto n = view.sendmmsg_to_some(msgs, 0, ec);
  if (ec || n != 2)
    return 1;
  if (msgs[0].bytes_transferred != 3 || msgs[1].bytes_transferred != 3)
    return 2;

  std::array<char, 8> b1{};
  std::array<char, 8> b2{};
  udp::endpoint from1, from2;
  if (recv1.receive_from(asio::buffer(b1), from1) != 3)
    return 3;
  if (recv2.receive_from(asio::buffer(b2), from2) != 3)
    return 4;
  if (std::string_view(b1.data(), 3) != "one" ||
      std::string_view(b2.data(), 3) != "two")
    return 5;

  // Non-zero flags: error-code version reports exactly invalid_argument and
  // sends nothing.
  {
    std::array<sdesc, 1> one{};
    one[0].buffers = asio::buffer(p1);
    one[0].destination = recv1.local_endpoint();
    asio::error_code flags_ec;
    auto sent = view.sendmmsg_to_some(one, 1, flags_ec);
    if (sent != 0 || flags_ec != asio::error::invalid_argument)
      return 6;
    // The peer queue stays empty.
    recv1.non_blocking(true);
    std::array<char, 8> probe_buf{};
    udp::endpoint probe_from;
    asio::error_code probe_ec;
    recv1.receive_from(asio::buffer(probe_buf), probe_from, 0, probe_ec);
    if (probe_ec != asio::error::would_block)
      return 7;
  }

  // Throwing version reports the same error.
  {
    std::array<sdesc, 1> one{};
    one[0].buffers = asio::buffer(p1);
    one[0].destination = recv1.local_endpoint();
    bool threw = false;
    try {
      (void)view.sendmmsg_to_some(one, 1);
    } catch (const asio::system_error& e) {
      threw = (e.code() == asio::error::invalid_argument);
    }
    if (!threw)
      return 8;
  }

  // (ec) and () overloads also send.
  {
    std::array<sdesc, 1> one{};
    one[0].buffers = asio::buffer(p1);
    one[0].destination = recv1.local_endpoint();
    asio::error_code plain_ec;
    if (view.sendmmsg_to_some(one, plain_ec) != 1 || plain_ec)
      return 9;
    if (recv1.receive_from(asio::buffer(b1), from1) != 3)
      return 10;
  }
  {
    std::array<sdesc, 1> one{};
    one[0].buffers = asio::buffer(p1);
    one[0].destination = recv1.local_endpoint();
    if (view.sendmmsg_to_some(one) != 1)
      return 11;
    if (recv1.receive_from(asio::buffer(b1), from1) != 3)
      return 12;
  }

  return 0;
}

// V06: sync recvmmsg_from_some (four overloads): one packet into 32 slots on a
// blocking socket returns immediately; the second slot stays a sentinel and a
// later user non-blocking empty read reports would_block.
int run_v06() {
  asio::io_context io;
  const udp::endpoint loopback(asio::ip::address_v4::loopback(), 0);
  socket_t sender(io, loopback);
  socket_t receiver(io, loopback);
  udp_mmsg_view view(receiver);

  using rdesc = asio::mmsg::recv_from_message<udp::endpoint>;
  std::array<std::array<char, 8>, 32> storage{};
  std::array<rdesc, 32> msgs{};
  for (std::size_t i = 0; i < msgs.size(); ++i) {
    msgs[i].buffers = asio::buffer(storage[i]);
    msgs[i].bytes_transferred = 777;
    msgs[i].flags = 55;
    msgs[i].source = udp::endpoint(asio::ip::address_v4::loopback(), 9999);
  }

  const std::array<char, 3> payload{'o', 'n', 'e'};
  sender.send_to(asio::buffer(payload), receiver.local_endpoint());

  asio::error_code ec = asio::error::invalid_argument;
  auto n = view.recvmmsg_from_some(msgs, 0, ec);
  if (ec || n != 1)
    return 1;
  if (msgs[0].bytes_transferred != 3 || msgs[0].flags != 0)
    return 2;
  if (msgs[0].source != sender.local_endpoint())
    return 3;
  if (std::string_view(storage[0].data(), 3) != "one")
    return 4;

  // The second slot keeps its sentinel values.
  if (msgs[1].bytes_transferred != 777 || msgs[1].flags != 55 ||
      msgs[1].source != udp::endpoint(asio::ip::address_v4::loopback(), 9999))
    return 5;

  // A user non-blocking empty read reports would_block.
  receiver.non_blocking(true);
  {
    std::array<char, 8> probe_buf{};
    udp::endpoint probe_from;
    asio::error_code probe_ec;
    receiver.receive_from(asio::buffer(probe_buf), probe_from, 0, probe_ec);
    if (probe_ec != asio::error::would_block)
      return 6;
  }

  // The (ec) and () overloads also receive.
  sender.send_to(asio::buffer(payload), receiver.local_endpoint());
  receiver.non_blocking(false);
  {
    std::array<char, 8> one_buf{};
    std::array<rdesc, 1> one{};
    one[0].buffers = asio::buffer(one_buf);
    asio::error_code plain_ec;
    if (view.recvmmsg_from_some(one, plain_ec) != 1 || plain_ec)
      return 7;
    sender.send_to(asio::buffer(payload), receiver.local_endpoint());
    if (view.recvmmsg_from_some(one) != 1)
      return 8;
  }

  // Non-zero flags are rejected precisely.
  {
    std::array<char, 8> one_buf{};
    std::array<rdesc, 1> one{};
    one[0].buffers = asio::buffer(one_buf);
    asio::error_code flags_ec;
    if (view.recvmmsg_from_some(one, 1, flags_ec) != 0 ||
        flags_ec != asio::error::invalid_argument)
      return 9;
    bool threw = false;
    try {
      (void)view.recvmmsg_from_some(one, 1);
    } catch (const asio::system_error& e) {
      threw = (e.code() == asio::error::invalid_argument);
    }
    if (!threw)
      return 10;
  }

  return 0;
}

// V07: minimal sync loopback with views on both ends, then 16 pre-queued
// packets received in a single round.
int run_v07() {
  asio::io_context io;
  const udp::endpoint loopback(asio::ip::address_v4::loopback(), 0);
  socket_t sender(io, loopback);
  socket_t receiver(io, loopback);
  udp_mmsg_view send_view(sender);
  udp_mmsg_view recv_view(receiver);

  using sdesc = asio::mmsg::send_to_message<udp::endpoint>;
  using rdesc = asio::mmsg::recv_from_message<udp::endpoint>;

  // One packet minimal loop.
  {
    std::array<char, 5> payload{'h', 'e', 'l', 'l', 'o'};
    std::array<char, 8> storage{};
    std::array<sdesc, 1> tx{};
    tx[0].buffers = asio::buffer(payload);
    tx[0].destination = receiver.local_endpoint();
    asio::error_code ec;
    if (send_view.sendmmsg_to_some(tx, ec) != 1 || ec)
      return 1;
    std::array<rdesc, 1> rx{};
    rx[0].buffers = asio::buffer(storage);
    if (recv_view.recvmmsg_from_some(rx, ec) != 1 || ec)
      return 2;
    if (rx[0].bytes_transferred != 5 ||
        rx[0].source != sender.local_endpoint())
      return 3;
    if (std::string_view(storage.data(), 5) != "hello")
      return 4;
  }

  // 16 pre-queued packets received in a single round.
  constexpr std::size_t count = 16;
  std::array<std::array<char, 8>, count> payloads{};
  for (std::size_t i = 0; i < count; ++i) {
    payloads[i][0] = static_cast<char>(i);
    payloads[i][1] = static_cast<char>(i + 1);
    payloads[i][2] = static_cast<char>(i + 2);
    sender.send_to(asio::buffer(payloads[i].data(), 3),
                   receiver.local_endpoint());
  }

  std::array<std::array<char, 8>, count + 1> storage{};
  std::array<rdesc, count + 1> rx{};
  for (std::size_t i = 0; i < rx.size(); ++i) {
    rx[i].buffers = asio::buffer(storage[i]);
    rx[i].bytes_transferred = 0;
    rx[i].flags = 0;
  }

  asio::error_code ec;
  auto n = recv_view.recvmmsg_from_some(rx, ec);
  if (ec || n != count)
    return 5;
  for (std::size_t i = 0; i < count; ++i) {
    if (rx[i].bytes_transferred != 3 || rx[i].flags != 0)
      return 6;
    if (rx[i].source != sender.local_endpoint())
      return 7;
    if (std::string_view(storage[i].data(), 3) !=
        std::string_view(payloads[i].data(), 3))
      return 8;
  }
  // The tail slot is untouched.
  if (rx[count].bytes_transferred != 0 || rx[count].source != udp::endpoint{})
    return 9;

  return 0;
}

} // namespace

int main(int argc, char** argv) {
  if (argc != 2)
    return 2;
  const std::string_view id(argv[1]);
  if (id == "V01")
    return run_v01();
  if (id == "V02")
    return run_v02();
  if (id == "V03")
    return run_v03();
  if (id == "V04")
    return run_v04();
  if (id == "V05")
    return run_v05();
  if (id == "V06")
    return run_v06();
  if (id == "V07")
    return run_v07();
  return 1;
}
