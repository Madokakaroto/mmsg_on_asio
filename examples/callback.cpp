#include <mmsg/mmsg.hpp>
#include <asio/io_context.hpp>
#include <asio/ip/udp.hpp>
#include <asio/steady_timer.hpp>
#include <array>
#include <chrono>
#include <cstdio>

int main() {
  using asio::ip::udp;
  using asio::mmsg::udp_mmsg_view;

  asio::io_context io;
  const udp::endpoint loopback(asio::ip::address_v4::loopback(), 0);
  udp::socket sender(io, loopback);
  udp::socket receiver(io, loopback);
  const auto source = sender.local_endpoint();

  // These descriptors and their buffers stay valid through io.run().
  const std::array<char, 3> payload{'u', 'd', 'p'};
  std::array<char, 3> storage{};
  std::array<asio::mmsg::send_to_message<udp::endpoint>, 1> outgoing{{
      {asio::buffer(payload), receiver.local_endpoint()}}};
  std::array<asio::mmsg::recv_from_message<udp::endpoint>, 1> incoming{{
      {asio::buffer(storage)}}};
  std::size_t send_calls = 0;
  std::size_t receive_calls = 0;
  std::size_t sent = 0;
  std::size_t received = 0;
  asio::error_code send_error;
  asio::error_code receive_error;

  asio::steady_timer deadline(io, std::chrono::seconds(3));
  bool timed_out = false;
  deadline.async_wait([&](asio::error_code ec) {
    if (!ec) {
      timed_out = true;
      asio::error_code ignored;
      receiver.cancel(ignored);
      sender.cancel(ignored);
    }
  });

  udp_mmsg_view(receiver).async_recvmmsg_from_some(
      incoming, [&](asio::error_code ec, std::size_t count) {
        ++receive_calls;
        received = count;
        receive_error = ec;
        if (send_calls != 0)
          deadline.cancel();
      });
  udp_mmsg_view(sender).async_sendmmsg_to_some(
      outgoing, [&](asio::error_code ec, std::size_t count) {
        ++send_calls;
        sent = count;
        send_error = ec;
        if (ec || count != 1) {
          asio::error_code ignored;
          receiver.cancel(ignored);
        }
        if (receive_calls != 0)
          deadline.cancel();
      });
  io.run();

  const bool source_matches = incoming[0].source == source;
  const bool payload_matches = storage == payload;
  if (timed_out || send_calls != 1 || receive_calls != 1 || send_error ||
      receive_error || sent != 1 || received != 1 || !source_matches ||
      !payload_matches || outgoing[0].bytes_transferred != payload.size() ||
      incoming[0].bytes_transferred != payload.size() || incoming[0].flags != 0) {
    std::fprintf(stderr,
                 "expected one successful send and receive of 3 bytes, got "
                 "calls=%zu/%zu, datagrams=%zu/%zu, bytes=%zu/%zu, "
                 "errors=%s/%s, source_match=%d, payload_match=%d, flags=%d, timed_out=%d\n",
                 send_calls, receive_calls, sent, received,
                 outgoing[0].bytes_transferred, incoming[0].bytes_transferred,
                 send_error.message().c_str(), receive_error.message().c_str(),
                 source_matches, payload_matches, incoming[0].flags, timed_out);
    return 1;
  }
  std::puts("received one 3-byte datagram");
  return 0;
}
