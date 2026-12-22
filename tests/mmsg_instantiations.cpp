// X01: real instantiation of the four primitive directions (sync and async).
// Only the public umbrella header and Asio public headers are used.
#include <mmsg/mmsg.hpp>

#include <asio/any_io_executor.hpp>
#include <asio/buffer.hpp>
#include <asio/io_context.hpp>
#include <asio/ip/udp.hpp>
#include <array>
#include <cstddef>
#include <string_view>

namespace {

using asio::ip::udp;
using asio::mmsg::udp_mmsg_view;
using socket_t = asio::basic_datagram_socket<udp, asio::any_io_executor>;
using send_to_desc = asio::mmsg::send_to_message<udp::endpoint>;
using recv_from_desc = asio::mmsg::recv_from_message<udp::endpoint>;
using send_desc = asio::mmsg::send_message<>;
using recv_desc = asio::mmsg::recv_message<>;

struct state {
  int calls = 0;
  asio::error_code ec{};
  std::size_t count = 0;
};

} // namespace

bool exercise_primitives() {
  const udp::endpoint loopback(asio::ip::address_v4::loopback(), 0);

  // ---- unconnected: send_to / recv_from, sync ----
  {
    asio::io_context io;
    socket_t sender(io, loopback);
    socket_t receiver(io, loopback);
    udp_mmsg_view sv(sender);
    udp_mmsg_view rv(receiver);

    const std::array<char, 2> payload{'s', '1'};
    std::array<send_to_desc, 1> tx{};
    tx[0].buffers = asio::buffer(payload);
    tx[0].destination = receiver.local_endpoint();
    asio::error_code ec;
    if (sv.sendmmsg_to_some(tx, ec) != 1 || ec)
      return false;
    if (tx[0].bytes_transferred != 2)
      return false;

    std::array<char, 4> storage{};
    std::array<recv_from_desc, 1> rx{};
    rx[0].buffers = asio::buffer(storage);
    if (rv.recvmmsg_from_some(rx, ec) != 1 || ec)
      return false;
    if (rx[0].bytes_transferred != 2 ||
        std::string_view(storage.data(), 2) != "s1")
      return false;
    if (rx[0].source != sender.local_endpoint())
      return false;
  }

  // ---- unconnected: send_to / recv_from, async ----
  {
    asio::io_context io;
    socket_t sender(io, loopback);
    socket_t receiver(io, loopback);
    udp_mmsg_view sv(sender);
    udp_mmsg_view rv(receiver);

    std::array<char, 4> storage{};
    std::array<recv_from_desc, 1> rx{};
    rx[0].buffers = asio::buffer(storage);
    state rst;
    rv.async_recvmmsg_from_some(rx, [&](asio::error_code ec, std::size_t n) {
      ++rst.calls;
      rst.ec = ec;
      rst.count = n;
    });

    const std::array<char, 2> payload{'a', '1'};
    std::array<send_to_desc, 1> tx{};
    tx[0].buffers = asio::buffer(payload);
    tx[0].destination = receiver.local_endpoint();
    state sst;
    sv.async_sendmmsg_to_some(tx, [&](asio::error_code ec, std::size_t n) {
      ++sst.calls;
      sst.ec = ec;
      sst.count = n;
    });
    io.run();
    if (sst.calls != 1 || sst.ec || sst.count != 1)
      return false;
    if (rst.calls != 1 || rst.ec || rst.count != 1)
      return false;
    if (std::string_view(storage.data(), 2) != "a1")
      return false;
  }

  // ---- connected: send / recv, sync ----
  {
    asio::io_context io;
    socket_t a(io, loopback);
    socket_t b(io, loopback);
    a.connect(b.local_endpoint());
    b.connect(a.local_endpoint());
    udp_mmsg_view av(a);
    udp_mmsg_view bv(b);

    const std::array<char, 2> payload{'c', '1'};
    std::array<send_desc, 1> tx{};
    tx[0].buffers = asio::buffer(payload);
    asio::error_code ec;
    if (av.sendmmsg_some(tx, ec) != 1 || ec)
      return false;
    if (tx[0].bytes_transferred != 2)
      return false;

    std::array<char, 4> storage{};
    std::array<recv_desc, 1> rx{};
    rx[0].buffers = asio::buffer(storage);
    if (bv.recvmmsg_some(rx, ec) != 1 || ec)
      return false;
    if (rx[0].bytes_transferred != 2 ||
        std::string_view(storage.data(), 2) != "c1")
      return false;
  }

  // ---- connected: send / recv, async ----
  {
    asio::io_context io;
    socket_t a(io, loopback);
    socket_t b(io, loopback);
    a.connect(b.local_endpoint());
    b.connect(a.local_endpoint());
    udp_mmsg_view av(a);
    udp_mmsg_view bv(b);

    std::array<char, 4> storage{};
    std::array<recv_desc, 1> rx{};
    rx[0].buffers = asio::buffer(storage);
    state rst;
    bv.async_recvmmsg_some(rx, [&](asio::error_code ec, std::size_t n) {
      ++rst.calls;
      rst.ec = ec;
      rst.count = n;
    });

    const std::array<char, 2> payload{'d', '1'};
    std::array<send_desc, 1> tx{};
    tx[0].buffers = asio::buffer(payload);
    state sst;
    av.async_sendmmsg_some(tx, [&](asio::error_code ec, std::size_t n) {
      ++sst.calls;
      sst.ec = ec;
      sst.count = n;
    });
    io.run();
    if (sst.calls != 1 || sst.ec || sst.count != 1)
      return false;
    if (rst.calls != 1 || rst.ec || rst.count != 1)
      return false;
    if (std::string_view(storage.data(), 2) != "d1")
      return false;
  }

  return true;
}
