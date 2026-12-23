#if !defined(ASIO_STANDALONE)
# error "mmsg::mmsg must propagate ASIO_STANDALONE"
#endif
#if defined(MMSG_EXPECT_HOST_ASIO_PROP) && (!defined(MMSG_HOST_ASIO_PROP) || MMSG_HOST_ASIO_PROP != 1)
# error "Host::asio usage requirements did not propagate"
#endif

#include <mmsg/mmsg.hpp>
#include <asio/io_context.hpp>
#include <asio/ip/udp.hpp>
#include <algorithm>
#include <array>
#include <cstdio>
#include <string_view>

#ifdef _MSVC_LANG
static_assert(_MSVC_LANG >= 202002L);
#else
static_assert(__cplusplus >= 202002L);
#endif
static_assert(ASIO_MMSG_VERSION == MMSG_EXPECTED_VERSION);

int main() {
  using asio::ip::udp;
  using asio::mmsg::udp_mmsg_view;
  asio::io_context io;
  const udp::endpoint loopback(asio::ip::address_v4::loopback(), 0);
  udp::socket sender(io, loopback);
  udp::socket receiver(io, loopback);
  const auto source = sender.local_endpoint();
  const auto destination = receiver.local_endpoint();
  const std::array<std::string_view, 2> payloads{"one", "three"};
  std::array<asio::mmsg::send_to_message<udp::endpoint>, 2> tx{};
  std::array<asio::mmsg::recv_from_message<udp::endpoint>, 2> rx{};
  std::array<std::array<char, 8>, 2> storage{};
  for (std::size_t i = 0; i < tx.size(); ++i) {
    tx[i] = {asio::buffer(payloads[i]), destination};
    rx[i].buffers = asio::buffer(storage[i]);
  }

  asio::error_code ec;
  const auto sent = asio::sendmmsg_to(udp_mmsg_view(sender), tx, ec);
  if (ec || sent != tx.size()) {
    std::fprintf(stderr, "installed send: expected %zu datagrams, got %zu, ec=%s\n",
                 tx.size(), sent, ec.message().c_str());
    return 1;
  }
  const auto received = asio::recvmmsg_from(udp_mmsg_view(receiver), rx, ec);
  if (ec || received != rx.size()) {
    std::fprintf(stderr, "installed receive: expected %zu datagrams, got %zu, ec=%s\n",
                 rx.size(), received, ec.message().c_str());
    return 1;
  }
  for (std::size_t i = 0; i < rx.size(); ++i) {
    const auto expected = payloads[i];
    const bool content_matches = std::equal(expected.begin(), expected.end(), storage[i].begin());
    if (tx[i].bytes_transferred != expected.size() ||
        rx[i].bytes_transferred != expected.size() || rx[i].source != source ||
        !content_matches || (rx[i].flags & asio::mmsg::message_truncated) != 0) {
      std::fprintf(stderr,
                   "installed datagram %zu: expected %zu bytes with matching source "
                   "and content, got sent=%zu, received=%zu, source_match=%d, "
                   "content_match=%d, flags=%d\n",
                   i, expected.size(), tx[i].bytes_transferred, rx[i].bytes_transferred,
                   rx[i].source == source, content_matches, rx[i].flags);
      return 1;
    }
  }
  return 0;
}
