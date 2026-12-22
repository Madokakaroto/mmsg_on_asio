// X02: real instantiation of the composed algorithm direction set, sync and
// async, with a completion condition and a real coroutine consumption.
#include <mmsg/mmsg.hpp>

#include <asio/any_io_executor.hpp>
#include <asio/as_tuple.hpp>
#include <asio/buffer.hpp>
#include <asio/co_spawn.hpp>
#include <asio/io_context.hpp>
#include <asio/ip/udp.hpp>
#include <asio/use_awaitable.hpp>
#include <array>
#include <cstddef>
#include <exception>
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

// Named coroutine: views by value; tx/rx and results by reference, all owned
// by the caller's frame and outliving io.run().
asio::awaitable<void> exercise_connected_async(udp_mmsg_view av,
                                               udp_mmsg_view bv,
                                               std::array<send_desc, 1>* tx,
                                               std::array<recv_desc, 1>* rx,
                                               std::size_t* rn, std::size_t* wn) {
  *wn = co_await asio::async_sendmmsg(av, *tx, asio::transfer_all(),
                                      asio::use_awaitable);
  auto [er, r] = co_await asio::async_recvmmsg(
      bv, *rx, asio::transfer_all(), asio::as_tuple(asio::use_awaitable));
  if (er)
    throw std::runtime_error("recv failed");
  *rn = r;
}

// Validates the coroutine results; fed separately so the check can be
// exercised with bad inputs without running the network path.
bool check_connected_async_result(bool threw, std::size_t rn, std::size_t wn,
                                  std::string_view payload) {
  if (threw)
    return false;
  return rn == 1 && wn == 1 && payload == "z1";
}

} // namespace

bool exercise_algorithms() {
  const udp::endpoint loopback(asio::ip::address_v4::loopback(), 0);

  // ---- unconnected: sync sendmmsg_to / recvmmsg_from with condition ----
  {
    asio::io_context io;
    socket_t sender(io, loopback);
    socket_t receiver(io, loopback);
    udp_mmsg_view sv(sender);
    udp_mmsg_view rv(receiver);

    const std::array<char, 2> p1{'a', '1'};
    const std::array<char, 2> p2{'b', '2'};
    std::array<send_to_desc, 2> tx{};
    tx[0].buffers = asio::buffer(p1);
    tx[0].destination = receiver.local_endpoint();
    tx[1].buffers = asio::buffer(p2);
    tx[1].destination = receiver.local_endpoint();
    asio::error_code ec;
    if (asio::sendmmsg_to(sv, tx, asio::transfer_all(), ec) != 2 || ec)
      return false;

    std::array<std::array<char, 4>, 2> storage{};
    std::array<recv_from_desc, 2> rx{};
    rx[0].buffers = asio::buffer(storage[0]);
    rx[1].buffers = asio::buffer(storage[1]);
    if (asio::recvmmsg_from(rv, rx, asio::transfer_exactly(2), ec) != 2 || ec)
      return false;
    if (std::string_view(storage[0].data(), 2) != "a1" ||
        std::string_view(storage[1].data(), 2) != "b2")
      return false;
  }

  // ---- unconnected: async sendmmsg_to / async recvmmsg_from ----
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
    asio::async_recvmmsg_from(rv, rx, asio::transfer_all(),
                              [&](asio::error_code ec, std::size_t n) {
                                ++rst.calls;
                                rst.ec = ec;
                                rst.count = n;
                              });

    const std::array<char, 2> p{'x', '1'};
    std::array<send_to_desc, 1> tx{};
    tx[0].buffers = asio::buffer(p);
    tx[0].destination = receiver.local_endpoint();
    state sst;
    asio::async_sendmmsg_to(sv, tx, asio::transfer_all(),
                             [&](asio::error_code ec, std::size_t n) {
                               ++sst.calls;
                               sst.ec = ec;
                               sst.count = n;
                             });
    io.run();
    if (sst.calls != 1 || sst.ec || sst.count != 1)
      return false;
    if (rst.calls != 1 || rst.ec || rst.count != 1)
      return false;
    if (std::string_view(storage.data(), 2) != "x1")
      return false;
  }

  // ---- connected: sync sendmmsg / recvmmsg ----
  {
    asio::io_context io;
    socket_t a(io, loopback);
    socket_t b(io, loopback);
    a.connect(b.local_endpoint());
    b.connect(a.local_endpoint());
    udp_mmsg_view av(a);
    udp_mmsg_view bv(b);

    const std::array<char, 2> p{'y', '1'};
    std::array<send_desc, 1> tx{};
    tx[0].buffers = asio::buffer(p);
    asio::error_code ec;
    if (asio::sendmmsg(av, tx, asio::transfer_all(), ec) != 1 || ec)
      return false;

    std::array<char, 4> storage{};
    std::array<recv_desc, 1> rx{};
    rx[0].buffers = asio::buffer(storage);
    if (asio::recvmmsg(bv, rx, asio::transfer_exactly(1), ec) != 1 || ec)
      return false;
    if (std::string_view(storage.data(), 2) != "y1")
      return false;
  }

  // ---- connected: async sendmmsg / async recvmmsg with coroutine ----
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
    const std::array<char, 2> p{'z', '1'};
    std::array<send_desc, 1> tx{};
    tx[0].buffers = asio::buffer(p);

    std::size_t rn = 0;
    std::size_t wn = 0;
    std::exception_ptr eptr;
    int completions = 0;
    asio::co_spawn(
        io,
        exercise_connected_async(av, bv, &tx, &rx, &rn, &wn),
        [&](std::exception_ptr e) {
          eptr = e;
          ++completions;
        });
    io.run();
    if (completions != 1)
      return false;
    if (eptr)
      return false;
    auto payload = std::string_view(storage.data(), 2);
    if (!check_connected_async_result(false, rn, wn, payload))
      return false;
    // Fixture self-check: bad inputs must be rejected by the same predicate.
    if (check_connected_async_result(true, 1, 1, "z1"))
      return false;
    if (check_connected_async_result(false, 0, 1, "z1"))
      return false;
    if (check_connected_async_result(false, 1, 0, "z1"))
      return false;
    if (check_connected_async_result(false, 1, 1, "zz"))
      return false;
  }

  return true;
}
