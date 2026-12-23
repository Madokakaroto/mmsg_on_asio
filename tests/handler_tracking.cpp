#include <mmsg/mmsg.hpp>
#include <asio/bind_immediate_executor.hpp>
#include <asio/io_context.hpp>
#include <asio/post.hpp>
#include <array>
#include <cstdio>
#include <string_view>

namespace {

using asio::ip::udp;
using asio::mmsg::udp_mmsg_view;
using recv_desc = asio::mmsg::recv_from_message<udp::endpoint>;

const udp::endpoint loopback(asio::ip::address_v4::loopback(), 0);

int receive(bool immediate) {
  asio::io_context io;
  asio::io_context other;
  udp::socket receiver(io, loopback);
  udp::socket sender(io, loopback);
  udp_mmsg_view view(receiver);
  const auto source = sender.local_endpoint();
  const std::array<char, 3> payload{'u', 'd', 'p'};
  std::array<char, payload.size()> storage{};
  std::array<recv_desc, 1> rx{{{asio::buffer(storage)}}};
  std::size_t calls = 0;
  std::size_t count = 0;
  asio::error_code result;
  bool inside_initiation = false;
  bool location_ok = false;
  auto handler = [&](asio::error_code ec, std::size_t n) {
    ++calls;
    count = n;
    result = ec;
    location_ok = immediate
        ? other.get_executor().running_in_this_thread() && inside_initiation
        : io.get_executor().running_in_this_thread() && !inside_initiation;
  };

  if (!immediate) {
    inside_initiation = true;
    view.async_recvmmsg_from_some(rx, handler);
    inside_initiation = false;
    if (calls != 0) {
      std::fprintf(stderr, "track.normal before send: expected 0 calls, got %zu\n",
                   calls);
      return 1;
    }
  }

  asio::error_code ec;
  const auto sent = sender.send_to(asio::buffer(payload),
                                   receiver.local_endpoint(), 0, ec);
  if (ec || sent != payload.size()) {
    std::fprintf(stderr, "track send: expected %zu bytes, got %zu, ec=%s\n",
                 payload.size(), sent, ec.message().c_str());
    return 1;
  }

  if (immediate) {
    std::array<char, payload.size()> peek{};
    udp::endpoint peer;
    const auto size = receiver.receive_from(asio::buffer(peek), peer,
                                             udp::socket::message_peek, ec);
    if (ec || size != payload.size() || peek != payload || peer != source) {
      std::fprintf(stderr,
                   "track.immediate peek: expected %zu matching bytes from sender, "
                   "got %zu, payload_match=%d, source_match=%d, ec=%s\n",
                   payload.size(), size, peek == payload, peer == source,
                   ec.message().c_str());
      return 1;
    }
    asio::post(other, [&] {
      inside_initiation = true;
      view.async_recvmmsg_from_some(
          rx, asio::bind_immediate_executor(other.get_executor(), handler));
      inside_initiation = false;
    });
    other.run();
  }
  io.run();

  const auto& received = rx[0];
  if (calls != 1 || result || count != 1 || !location_ok ||
      received.bytes_transferred != payload.size() || received.source != source ||
      storage != payload) {
    std::fprintf(stderr,
                 "track.%s: expected one successful call on its executor, one "
                 "%zu-byte datagram from sender, got calls=%zu, ec=%s, count=%zu, "
                 "location_ok=%d, bytes=%zu, source_match=%d, payload_match=%d\n",
                 immediate ? "immediate" : "normal", payload.size(), calls,
                 result.message().c_str(), count, location_ok,
                 received.bytes_transferred, received.source == source,
                 storage == payload);
    return 1;
  }
  return 0;
}

int abandon() {
  std::array<char, 3> storage{};
  constexpr std::size_t sentinel = 42;
  std::array<recv_desc, 1> rx{{{asio::buffer(storage), loopback, sentinel}}};
  std::size_t calls = 0;
  {
    asio::io_context io;
    udp::socket receiver(io, loopback);
    udp_mmsg_view(receiver).async_recvmmsg_from_some(
        rx, [&](asio::error_code, std::size_t) { ++calls; });
  }
  if (calls != 0 || rx[0].bytes_transferred != sentinel ||
      rx[0].source != loopback) {
    std::fprintf(stderr,
                 "track.abandon: expected calls=0, bytes=%zu, unchanged source, "
                 "got calls=%zu, bytes=%zu, source_unchanged=%d\n",
                 sentinel, calls, rx[0].bytes_transferred, rx[0].source == loopback);
    return 1;
  }
  return 0;
}

} // namespace

int main(int argc, char** argv) {
  const std::string_view scenario = argc == 2 ? argv[1] : "";
  if (scenario == "normal") return receive(false);
  if (scenario == "immediate") return receive(true);
  if (scenario == "abandon") return abandon();
  std::fputs("Expected one tracking scenario: normal, immediate or abandon\n", stderr);
  return 1;
}
