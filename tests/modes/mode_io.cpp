#include "host_policy.hpp"
#include <mmsg/mmsg.hpp>
#include <asio/buffer.hpp>
#include <asio/error.hpp>
#include <asio/io_context.hpp>
#include <asio/ip/udp.hpp>
#include <asio/system_error.hpp>
#include <array>
#include <cstddef>
#include <iostream>
#include <string_view>

namespace mode_test {
namespace {

using asio::ip::udp;
using asio::mmsg::udp_mmsg_view;
using send_message = asio::mmsg::send_to_message<udp::endpoint>;
using recv_message = asio::mmsg::recv_from_message<udp::endpoint>;

const udp::endpoint loopback(asio::ip::address_v4::loopback(), 0);

struct sockets {
  asio::io_context io;
  udp::socket sender{io, loopback};
  udp::socket receiver{io, loopback};
  udp_mmsg_view send{sender};
  udp_mmsg_view recv{receiver};
};

bool check_result(const char* scenario, const asio::error_code& ec,
                  std::size_t count, const asio::error_code& expected,
                  std::size_t expected_count) {
  const bool matches_error = expected ? ec == expected : !ec;
  if (matches_error && count == expected_count)
    return true;
  std::cerr << "mode [" << scenario << "] expected (" << expected << ','
            << expected_count << "), got (" << ec << ',' << count << ")\n";
  return false;
}

struct completion {
  auto handler() {
    return [this](asio::error_code error, std::size_t transferred) {
      ++calls;
      ec = error;
      count = transferred;
    };
  }

  bool check(const char* scenario, const asio::error_code& expected,
             std::size_t expected_count) const {
    if (calls != 1) {
      std::cerr << "mode [" << scenario << "] expected one callback, got "
                << calls << '\n';
      return false;
    }
    return check_result(scenario, ec, count, expected, expected_count);
  }

  int calls = 0;
  asio::error_code ec;
  std::size_t count = 0;
};

bool check_received(const char* scenario, const recv_message& received,
                    std::string_view data, std::string_view payload,
                    const udp::endpoint& source) {
  if (received.bytes_transferred == payload.size() && received.flags == 0 &&
      data.substr(0, payload.size()) == payload && received.source == source)
    return true;
  std::cerr << "mode [" << scenario << "] expected bytes=" << payload.size()
            << " flags=0 payload=" << payload << " source=" << source
            << ", got bytes=" << received.bytes_transferred << " flags="
            << received.flags << " payload=" << data << " source="
            << received.source << '\n';
  return false;
}

} // namespace

bool run_sync() {
  sockets pair;
  const auto destination = pair.receiver.local_endpoint();
  const auto source = pair.sender.local_endpoint();
  constexpr std::string_view first = "ab";
  constexpr std::string_view second = "xyz";
  std::array<send_message, 2> tx{
      {{asio::buffer(first), destination}, {asio::buffer(second), destination}}};
  std::array<char, 3> data1{};
  std::array<char, 3> data2{};
  std::array<recv_message, 2> rx{{{asio::buffer(data1)}, {asio::buffer(data2)}}};
  pair.receiver.non_blocking(true);
  asio::error_code ec;
  const auto sent = asio::sendmmsg_to(pair.send, tx, ec);
  if (!check_result("sync send", ec, sent, {}, 2))
    return false;
  const auto received = asio::recvmmsg_from(pair.recv, rx, ec);
  if (!check_result("sync receive", ec, received, {}, 2) ||
      !check_received("sync first", rx[0], {data1.data(), data1.size()}, first,
                      source) ||
      !check_received("sync second", rx[1], {data2.data(), data2.size()}, second,
                      source))
    return false;
  std::cout << "mode [sync] sent=" << sent << " received=" << received << '\n';
  return true;
}

bool run_callback() {
  completion send_result;
  completion recv_result;
  constexpr std::string_view payload = "cb!";
  std::array<char, payload.size()> data{};
  std::array<recv_message, 1> rx{{{asio::buffer(data)}}};
  std::array<send_message, 1> tx{};
  sockets pair;
  tx[0] = {asio::buffer(payload), pair.receiver.local_endpoint()};
  pair.recv.async_recvmmsg_from_some(rx, recv_result.handler());
  pair.send.async_sendmmsg_to_some(tx, send_result.handler());
  pair.io.run();
  if (!send_result.check("callback send", {}, 1) ||
      !recv_result.check("callback receive", {}, 1) ||
      !check_received("callback packet", rx[0], {data.data(), data.size()},
                      payload, pair.sender.local_endpoint()))
    return false;
  std::cout << "mode [callback] send_calls=" << send_result.calls
            << " recv_calls=" << recv_result.calls
            << " received=" << recv_result.count << '\n';
  return true;
}

bool run_error() {
  const asio::error_code invalid = asio::error::invalid_argument;
  completion result;
  constexpr std::string_view payload = "bad";
  std::array<char, payload.size()> data{};
  std::array<recv_message, 1> rx{{{asio::buffer(data)}}};
  sockets pair;
  std::array<send_message, 1> tx{
      {{asio::buffer(payload), pair.receiver.local_endpoint()}}};
  asio::error_code ec;
  const auto sent = pair.send.sendmmsg_to_some(tx, 1, ec);
  if (!check_result("illegal sync flags", ec, sent, invalid, 0))
    return false;
  pair.recv.async_recvmmsg_from_some(rx, 1, result.handler());
  pair.io.run();
  if (!result.check("illegal async flags", invalid, 0))
    return false;

#if !defined(ASIO_NO_EXCEPTIONS)
  auto thrown_count = std::size_t{0};
  asio::error_code thrown_error;
  try {
    thrown_count = asio::sendmmsg_to(pair.send, tx, 1);
  } catch (const asio::system_error& e) {
    thrown_error = e.code();
  }
  if (!check_result("throwing flags", thrown_error, thrown_count, invalid, 0))
    return false;
#endif

  std::cout << "mode [error] sync=(" << ec << ',' << sent << ") async=("
            << result.ec << ',' << result.count << ") calls=" << result.calls
            << '\n';
  return true;
}

} // namespace mode_test
