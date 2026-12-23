#include <mmsg/mmsg.hpp>
#include <asio/io_context.hpp>
#include <asio/ip/udp.hpp>
#include <array>
#include <span>

using asio::ip::udp;
using batch = std::array<asio::mmsg::recv_from_message<udp::endpoint>, 2>;

static_assert(asio::mmsg::mutable_message_range<batch&>);
static_assert(asio::mmsg::mutable_message_range<std::span<batch::value_type>>);
static_assert(!asio::mmsg::mutable_message_range<const batch&>);
static_assert(!asio::mmsg::mutable_message_range<batch>);
static_assert(asio::mmsg::max_batch_size == 1024);
static_assert(ASIO_MMSG_VERSION_MAJOR == MMSG_EXPECTED_VERSION_MAJOR);
static_assert(ASIO_MMSG_VERSION_MINOR == MMSG_EXPECTED_VERSION_MINOR);
static_assert(ASIO_MMSG_VERSION_PATCH == MMSG_EXPECTED_VERSION_PATCH);
static_assert(ASIO_MMSG_VERSION_MINOR < 1000 && ASIO_MMSG_VERSION_PATCH < 100);
static_assert(ASIO_MMSG_VERSION == MMSG_EXPECTED_VERSION_MAJOR * 100000 +
                                     MMSG_EXPECTED_VERSION_MINOR * 100 +
                                     MMSG_EXPECTED_VERSION_PATCH);

int main() {
  // Check descriptor interoperability with stock Asio, not batch I/O.
  asio::io_context io;
  const udp::endpoint loopback(asio::ip::address_v4::loopback(), 0);
  udp::socket sender(io, loopback);
  udp::socket receiver(io, loopback);
  const std::array<char, 4> payload{'m', 's', 'g', '!'};
  std::array<char, 4> storage{};
  asio::mmsg::send_to_message<udp::endpoint> tx{
      asio::buffer(payload), receiver.local_endpoint()};
  asio::mmsg::recv_from_message<udp::endpoint> rx{asio::buffer(storage)};
  const asio::mmsg::send_message<> connected_tx{};
  const asio::mmsg::recv_message<> connected_rx{};
  if (tx.bytes_transferred || rx.bytes_transferred || rx.flags ||
      rx.source != udp::endpoint{} ||
      connected_tx.bytes_transferred || connected_rx.bytes_transferred ||
      connected_rx.flags)
    return 1;

  tx.bytes_transferred = sender.send_to(tx.buffers, tx.destination);
  rx.bytes_transferred = receiver.receive_from(rx.buffers, rx.source);
  if (tx.bytes_transferred != payload.size() ||
      rx.bytes_transferred != payload.size() ||
      rx.source != sender.local_endpoint() || storage != payload)
    return 2;
}
