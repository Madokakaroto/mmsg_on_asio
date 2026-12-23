#include <winsock2.h>
#include <windows.h>

#if !defined(min) || !defined(max)
# error "mmsg.port.win_headers requires the Windows min and max macros"
#endif

#include <mmsg/mmsg.hpp>
#include <asio/buffer.hpp>
#include <asio/io_context.hpp>
#include <asio/ip/udp.hpp>
#include <array>
#include <iostream>

int main() {
  using asio::ip::udp;
  asio::io_context io;
  const udp::endpoint loopback(asio::ip::address_v4::loopback(), 0);
  udp::socket sender(io, loopback);
  udp::socket receiver(io, loopback);
  asio::mmsg::udp_mmsg_view send(sender);
  asio::mmsg::udp_mmsg_view receive(receiver);

  const std::array<char, 2> payload{'o', 'k'};
  std::array<char, 2> storage{};
  std::array<asio::mmsg::send_to_message<udp::endpoint>, 1> tx{
      {{asio::buffer(payload), receiver.local_endpoint()}}};
  std::array<asio::mmsg::recv_from_message<udp::endpoint>, 1> rx{
      {{asio::buffer(storage)}}};

  asio::error_code ec;
  const auto sent = send.sendmmsg_to_some(tx, ec);
  if (ec || sent != 1 || tx[0].bytes_transferred != payload.size()) {
    std::cerr << "mmsg.port.win_headers send expected success, 1 datagram, "
                 "2 bytes; got " << ec << ", " << sent << ", "
              << tx[0].bytes_transferred << '\n';
    return 1;
  }

  const auto received = receive.recvmmsg_from_some(rx, ec);
  const auto source = sender.local_endpoint();
  if (ec || received != 1 || rx[0].bytes_transferred != payload.size() ||
      rx[0].flags != 0 || rx[0].source != source || storage != payload) {
    std::cerr << "mmsg.port.win_headers receive expected success, 1 datagram, "
                 "2 bytes, flags 0, payload ok and source " << source
              << "; got " << ec << ", " << received << ", "
              << rx[0].bytes_transferred << ", " << rx[0].flags << ", "
              << storage[0] << storage[1] << ", " << rx[0].source << '\n';
    return 2;
  }
  return 0;
}
