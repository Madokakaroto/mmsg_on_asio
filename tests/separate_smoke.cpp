// G14: separate-compilation smoke test. This is the only TU that includes the
// implementation entries and executes one composed send/receive.
#include <asio/impl/src.hpp>
#include <mmsg/impl/src.hpp>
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
using send_desc = asio::mmsg::send_to_message<udp::endpoint>;
using recv_desc = asio::mmsg::recv_from_message<udp::endpoint>;

struct state {
  int calls = 0;
  asio::error_code ec{};
  std::size_t count = 0;
};

int run() {
  asio::io_context io;
  const udp::endpoint loopback(asio::ip::address_v4::loopback(), 0);
  socket_t sender(io, loopback);
  socket_t receiver(io, loopback);
  udp_mmsg_view sv(sender);
  udp_mmsg_view rv(receiver);

  std::array<char, 3> payload{'s', 'e', 'p'};
  std::array<send_desc, 1> tx{};
  tx[0].buffers = asio::buffer(payload);
  tx[0].destination = receiver.local_endpoint();

  std::array<char, 8> storage{};
  std::array<recv_desc, 1> rx{};
  rx[0].buffers = asio::buffer(storage);

  state sst, rst;
  asio::async_recvmmsg_from(
      rv, rx, [&](asio::error_code ec, std::size_t n) {
        ++rst.calls;
        rst.ec = ec;
        rst.count = n;
      });
  asio::async_sendmmsg_to(
      sv, tx, [&](asio::error_code ec, std::size_t n) {
        ++sst.calls;
        sst.ec = ec;
        sst.count = n;
      });
  io.run();

  if (sst.calls != 1 || sst.ec || sst.count != 1)
    return 1;
  if (rst.calls != 1 || rst.ec || rst.count != 1)
    return 2;
  if (std::string_view(storage.data(), 3) != "sep")
    return 3;
  return 0;
}

} // namespace

int main() {
  return run();
}
