#include <mmsg/mmsg.hpp>
#include <asio/as_tuple.hpp>
#include <asio/co_spawn.hpp>
#include <asio/io_context.hpp>
#include <asio/ip/udp.hpp>
#include <asio/steady_timer.hpp>
#include <asio/use_awaitable.hpp>
#include <array>
#include <chrono>
#include <cstdio>
#include <exception>
#include <string_view>

namespace {

using asio::ip::udp;
using asio::mmsg::udp_mmsg_view;

asio::awaitable<int> exchange(udp::socket& sender, udp::socket& receiver,
                             const bool& timed_out) {
  const auto destination = receiver.local_endpoint();
  const auto source = sender.local_endpoint();
  constexpr std::array<std::string_view, 2> payloads{"up", "down"};
  std::array<std::array<char, 64>, payloads.size()> storage{};
  std::array<asio::mmsg::send_to_message<udp::endpoint>, payloads.size()> outgoing{};
  std::array<asio::mmsg::recv_from_message<udp::endpoint>, payloads.size()> incoming{};
  for (std::size_t i = 0; i < payloads.size(); ++i) {
    outgoing[i] = {asio::buffer(payloads[i]), destination};
    incoming[i].buffers = asio::buffer(storage[i]);
  }

  if (timed_out)
    co_return 1;

  // Queue the datagrams before awaiting the composed receive.
  const auto [send_error, sent] = co_await asio::async_sendmmsg_to(
      udp_mmsg_view(sender), outgoing, asio::as_tuple(asio::use_awaitable));
  if (timed_out || send_error || sent != outgoing.size()) {
    std::fprintf(stderr, "send expected %zu datagrams, got %zu (%s)\n",
                 outgoing.size(), sent, send_error.message().c_str());
    co_return 1;
  }

  const auto [receive_error, received] = co_await asio::async_recvmmsg_from(
      udp_mmsg_view(receiver), incoming, asio::as_tuple(asio::use_awaitable));
  if (receive_error || received != incoming.size()) {
    std::fprintf(stderr, "receive expected %zu datagrams, got %zu (%s)\n",
                 incoming.size(), received, receive_error.message().c_str());
    co_return 1;
  }
  for (std::size_t i = 0; i < received; ++i) {
    const auto& message = incoming[i];
    const auto expected = payloads[i];
    if (message.source != source || message.flags != 0 ||
        outgoing[i].bytes_transferred != expected.size() ||
        message.bytes_transferred != expected.size() ||
        std::string_view(storage[i].data(), message.bytes_transferred) != expected) {
      std::fprintf(stderr,
                   "datagram %zu expected %zu matching bytes from sender, got "
                   "send=%zu receive=%zu source_match=%d flags=%d\n",
                   i, expected.size(), outgoing[i].bytes_transferred,
                   message.bytes_transferred, message.source == source, message.flags);
      co_return 1;
    }
  }
  std::printf("received %zu datagrams\n", received);
  co_return 0;
}

} // namespace

int main() {
  asio::io_context io;
  const udp::endpoint loopback(asio::ip::address_v4::loopback(), 0);
  udp::socket sender(io, loopback);
  udp::socket receiver(io, loopback);

  asio::steady_timer deadline(io, std::chrono::seconds(3));
  bool timed_out = false;
  deadline.async_wait([&](asio::error_code ec) {
    if (!ec) {
      timed_out = true;
      asio::error_code ignored;
      sender.cancel(ignored);
      receiver.cancel(ignored);
    }
  });

  int status = 1;
  asio::co_spawn(io, exchange(sender, receiver, timed_out),
                 [&](std::exception_ptr failure, int result) {
    deadline.cancel();
    if (failure) {
      try {
        std::rethrow_exception(failure);
      } catch (const std::exception& e) {
        std::fprintf(stderr, "coroutine failed: %s\n", e.what());
      }
      return;
    }
    status = result;
  });
  io.run();
  if (timed_out) {
    std::fputs("loopback deadline expired\n", stderr);
    return 1;
  }
  return status;
}
