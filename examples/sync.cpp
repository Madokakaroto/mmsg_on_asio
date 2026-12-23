#include <mmsg/mmsg.hpp>
#include <asio/io_context.hpp>
#include <asio/ip/udp.hpp>
#include <array>
#include <cstdio>
#include <string_view>

int main() {
  using asio::ip::udp;
  using asio::mmsg::udp_mmsg_view;

  asio::io_context io;
  const udp::endpoint loopback(asio::ip::address_v4::loopback(), 0);
  udp::socket sender(io, loopback);
  udp::socket receiver(io, loopback);
  const auto destination = receiver.local_endpoint();
  const auto source = sender.local_endpoint();

  constexpr std::array<std::string_view, 2> payloads{"hello", "batched UDP"};
  std::array<std::array<char, 64>, payloads.size()> storage{};
  std::array<asio::mmsg::send_to_message<udp::endpoint>, payloads.size()> outgoing{};
  std::array<asio::mmsg::recv_from_message<udp::endpoint>, payloads.size()> incoming{};
  for (std::size_t i = 0; i < payloads.size(); ++i) {
    outgoing[i] = {asio::buffer(payloads[i]), destination};
    incoming[i].buffers = asio::buffer(storage[i]);
  }

  // The composed functions fill the requested batch across as many rounds as needed.
  asio::error_code ec;
  const auto sent = asio::sendmmsg_to(udp_mmsg_view(sender), outgoing, ec);
  if (ec || sent != outgoing.size()) {
    std::fprintf(stderr, "send expected %zu datagrams, got %zu (%s)\n",
                 outgoing.size(), sent, ec.message().c_str());
    return 1;
  }
  const auto received = asio::recvmmsg_from(udp_mmsg_view(receiver), incoming, ec);
  if (ec || received != incoming.size()) {
    std::fprintf(stderr, "receive expected %zu datagrams, got %zu (%s)\n",
                 incoming.size(), received, ec.message().c_str());
    return 1;
  }

  for (std::size_t i = 0; i < received; ++i) {
    const auto& message = incoming[i];
    const auto expected = payloads[i];
    const bool truncated = (message.flags & asio::mmsg::message_truncated) != 0;
    if (message.source != source || truncated ||
        outgoing[i].bytes_transferred != expected.size() ||
        message.bytes_transferred != expected.size() ||
        std::string_view(storage[i].data(), message.bytes_transferred) != expected) {
      std::fprintf(stderr,
                   "datagram %zu expected %zu matching bytes from sender, got "
                   "send=%zu receive=%zu source_match=%d truncated=%d\n",
                   i, expected.size(), outgoing[i].bytes_transferred,
                   message.bytes_transferred, message.source == source, truncated);
      return 1;
    }
    std::printf("received %zu bytes: %.*s\n", message.bytes_transferred,
                static_cast<int>(message.bytes_transferred), storage[i].data());
  }
  return 0;
}
