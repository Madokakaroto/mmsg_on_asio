#include "host_policy.hpp"
#include <mmsg/mmsg.hpp>
#include <asio/as_tuple.hpp>
#include <asio/awaitable.hpp>
#include <asio/bind_cancellation_slot.hpp>
#include <asio/buffer.hpp>
#include <asio/cancellation_signal.hpp>
#include <asio/co_spawn.hpp>
#include <asio/error.hpp>
#include <asio/io_context.hpp>
#include <asio/ip/udp.hpp>
#include <asio/redirect_error.hpp>
#include <asio/use_awaitable.hpp>
#include <array>
#include <cstddef>
#include <exception>
#include <iostream>

namespace mode_test {
namespace {

using asio::ip::udp;
using asio::mmsg::udp_mmsg_view;
using send_batch = std::array<asio::mmsg::send_to_message<udp::endpoint>, 1>;
using recv_batch = std::array<asio::mmsg::recv_from_message<udp::endpoint>, 1>;

const udp::endpoint loopback(asio::ip::address_v4::loopback(), 0);

struct await_result {
  std::size_t sent = 0;
  std::size_t received = 0;
  asio::error_code tuple_error;
  std::size_t tuple_count = 0;
  asio::error_code redirected_error;
  std::size_t redirected_count = 0;
};

asio::awaitable<void> exchange(udp_mmsg_view sender, udp_mmsg_view receiver,
                               send_batch& tx, recv_batch& rx,
                               await_result& result) {
  result.sent =
      co_await asio::async_sendmmsg_to(sender, tx, asio::use_awaitable);
  result.received =
      co_await asio::async_recvmmsg_from(receiver, rx, asio::use_awaitable);
  const auto [ec, count] = co_await asio::async_recvmmsg_from(
      receiver, rx, 1, asio::as_tuple(asio::use_awaitable));
  result.tuple_error = ec;
  result.tuple_count = count;
  result.redirected_count = co_await asio::async_recvmmsg_from(
      receiver, rx, 1,
      asio::redirect_error(asio::use_awaitable, result.redirected_error));
}

} // namespace

bool run_await() {
  constexpr std::array<char, 3> payload{'c', 'o', '!'};
  std::array<char, payload.size()> data{};
  send_batch tx{};
  recv_batch rx{{{asio::buffer(data)}}};
  await_result result;
  int completions = 0;
  std::exception_ptr error;
  asio::io_context io;
  udp::socket sender(io, loopback);
  udp::socket receiver(io, loopback);
  tx[0] = {asio::buffer(payload), receiver.local_endpoint()};
  asio::co_spawn(io,
      exchange(udp_mmsg_view(sender), udp_mmsg_view(receiver), tx, rx, result),
      [&](std::exception_ptr e) {
        ++completions;
        error = e;
      });
  io.run();

  const auto source = sender.local_endpoint();
  if (completions != 1 || error || result.sent != 1 || result.received != 1 ||
      tx[0].bytes_transferred != payload.size() ||
      rx[0].bytes_transferred != payload.size() || rx[0].flags != 0 ||
      rx[0].source != source || data != payload) {
    std::cerr << "mode [awaitable] expected completions=1 exception=0 sent=1 "
                 "received=1 send_bytes=3 recv_bytes=3 flags=0 payload=co! "
                 "source=" << source << ", got completions=" << completions
              << " exception=" << static_cast<bool>(error)
              << " sent=" << result.sent << " received=" << result.received
              << " send_bytes=" << tx[0].bytes_transferred
              << " recv_bytes=" << rx[0].bytes_transferred
              << " flags=" << rx[0].flags << " payload=" << data[0] << data[1]
              << data[2] << " source=" << rx[0].source << '\n';
    return false;
  }

  const asio::error_code invalid = asio::error::invalid_argument;
  if (result.tuple_error != invalid || result.tuple_count != 0 ||
      result.redirected_error != invalid || result.redirected_count != 0) {
    std::cerr << "mode [awaitable] expected both errors (invalid_argument,0), "
                 "got as_tuple=(" << result.tuple_error << ','
              << result.tuple_count << ") redirect_error=("
              << result.redirected_error << ',' << result.redirected_count
              << ")\n";
    return false;
  }
  std::cout << "mode [awaitable] completions=" << completions
            << " sent=" << result.sent << " received=" << result.received
            << " as_tuple=(" << result.tuple_error << ',' << result.tuple_count
            << ") redirect_error=(" << result.redirected_error << ','
            << result.redirected_count << ")\n";
  return true;
}

bool run_cancel() {
  constexpr std::size_t sentinel_bytes = 61;
  constexpr asio::socket_base::message_flags sentinel_flags = 19;
  constexpr std::array<char, 3> sentinel_data{'-', '-', '-'};
  const udp::endpoint sentinel_source(asio::ip::address_v4::loopback(), 1);
  auto data = sentinel_data;
  recv_batch rx{{{asio::buffer(data), sentinel_source, sentinel_bytes,
                   sentinel_flags}}};
  asio::cancellation_signal signal;
  int calls = 0;
  asio::error_code ec;
  std::size_t count = 0;
  asio::io_context io;
  udp::socket receiver(io, loopback);
  udp_mmsg_view view(receiver);
  view.async_recvmmsg_from_some(rx, asio::bind_cancellation_slot(signal.slot(),
      [&](asio::error_code error, std::size_t received) {
        ++calls;
        ec = error;
        count = received;
      }));
  io.poll();
  const bool registered = signal.slot().has_handler();
  if (calls != 0 || !registered) {
    std::cerr << "mode [pending receive] expected calls=0 registered=1, "
                 "got calls=" << calls << " registered=" << registered << '\n';
    return false;
  }
  io.restart();
  signal.emit(asio::cancellation_type::terminal);
  io.run();

  if (calls != 1 || ec != asio::error::operation_aborted || count != 0 ||
      rx[0].bytes_transferred != sentinel_bytes || rx[0].flags != sentinel_flags ||
      rx[0].source != sentinel_source || data != sentinel_data) {
    std::cerr << "mode [cancel] expected calls=1 result=(operation_aborted,0) "
                 "bytes=" << sentinel_bytes << " flags=" << sentinel_flags
              << " source=" << sentinel_source << " payload=---, got calls="
              << calls << " result=(" << ec << ',' << count << ") bytes="
              << rx[0].bytes_transferred << " flags=" << rx[0].flags
              << " source=" << rx[0].source << " payload=" << data[0] << data[1]
              << data[2] << '\n';
    return false;
  }
  std::cout << "mode [cancel] calls=" << calls << " result=(" << ec << ','
            << count << ") descriptors preserved\n";
  return true;
}

} // namespace mode_test
