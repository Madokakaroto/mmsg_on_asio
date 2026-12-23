#include <mmsg/mmsg.hpp>
#include <asio/buffer.hpp>
#include <asio/error.hpp>
#include <asio/io_context.hpp>
#include <asio/ip/udp.hpp>
#include <asio/system_error.hpp>
#include <array>
#include <cstddef>
#include <iostream>
#include <iterator>
#include <new>

namespace {

struct failure_point {
  std::size_t fail_at;
  std::size_t attempts = 0;
  bool hit = false;
};

thread_local failure_point* active_failure = nullptr;

struct failure_window {
  explicit failure_window(failure_point& point) { active_failure = &point; }
  ~failure_window() { active_failure = nullptr; }

  failure_window(const failure_window&) = delete;
  failure_window& operator=(const failure_window&) = delete;
};

} // namespace

void* operator new[](std::size_t size, const std::nothrow_t&) noexcept {
  if (active_failure && ++active_failure->attempts == active_failure->fail_at) {
    active_failure->hit = true;
    return nullptr;
  }
  // Allocate through the ordinary array allocator, paired with delete[].
  try {
    return ::operator new[](size);
  } catch (const std::bad_alloc&) {
    return nullptr;
  }
}

namespace {

using asio::ip::udp;
using asio::mmsg::udp_mmsg_view;
using descriptor =
    asio::mmsg::send_to_message<udp::endpoint, std::array<asio::const_buffer, 3>>;

constexpr std::size_t batch_size = 33;
constexpr std::size_t sentinel_bytes = 47;
constexpr std::array<char, 3> payload{'o', 'o', 'm'};
const udp::endpoint loopback(asio::ip::address_v4::loopback(), 0);

struct fixture {
  fixture() {
    receiver.non_blocking(true);
    const auto destination = receiver.local_endpoint();
    const std::array buffers{
        asio::const_buffer(&payload[0], 1),
        asio::const_buffer(&payload[1], 1),
        asio::const_buffer(&payload[2], 1)};
    messages.fill(descriptor{buffers, destination, sentinel_bytes});
  }

  bool check_datagrams(const char* stage, std::size_t expected_packets,
                       std::size_t expected_bytes) {
    const auto destination = receiver.local_endpoint();
    for (std::size_t i = 0; i < messages.size(); ++i) {
      if (messages[i].bytes_transferred != expected_bytes ||
          messages[i].destination != destination) {
        std::cerr << "mode.oom [" << stage << "] descriptor " << i
                  << " expected bytes=" << expected_bytes
                  << " destination=" << destination
                  << ", got bytes=" << messages[i].bytes_transferred
                  << " destination=" << messages[i].destination << '\n';
        return false;
      }
    }

    const auto expected_source = sender.local_endpoint();
    std::array<char, payload.size()> received{};
    udp::endpoint source;
    asio::error_code ec;
    for (std::size_t i = 0; i < expected_packets; ++i) {
      const auto n = receiver.receive_from(asio::buffer(received), source, 0, ec);
      if (ec || n != payload.size() || received != payload ||
          source != expected_source) {
        std::cerr << "mode.oom [" << stage << "] packet " << i
                  << " expected success, payload=oom bytes=" << payload.size()
                  << " source=" << expected_source << ", got error=" << ec
                  << " payload=" << received[0] << received[1] << received[2]
                  << " bytes=" << n << " source=" << source << '\n';
        return false;
      }
    }
    const auto n = receiver.receive_from(asio::buffer(received), source, 0, ec);
    if (ec == asio::error::would_block && n == 0)
      return true;
    std::cerr << "mode.oom [" << stage << "] expected would_block,0 after "
              << expected_packets << " packets, got " << ec << ',' << n << '\n';
    return false;
  }

  asio::io_context io;
  udp::socket sender{io, loopback};
  udp::socket receiver{io, loopback};
  udp_mmsg_view view{sender};
  std::array<descriptor, batch_size> messages{};
};

bool check_injection(const char* stage, const failure_point& point,
                     const asio::error_code& ec, std::size_t count) {
  if (point.hit && point.attempts == point.fail_at &&
      ec == asio::error::no_memory && count == 0)
    return true;
  std::cerr << "mode.oom [" << stage << "] expected attempts=" << point.fail_at
            << " hit=1 result=(no_memory,0), got attempts=" << point.attempts
            << " hit=" << point.hit << " result=(" << ec << ',' << count
            << ")\n";
  return false;
}

bool sync_failure(const char* stage, std::size_t fail_at) {
  fixture f;
  failure_point point{fail_at};
  asio::error_code ec;
  std::size_t count = 0;
  {
    failure_window inject(point);
    count = f.view.sendmmsg_to_some(f.messages, ec);
  }
  if (!check_injection(stage, point, ec, count) ||
      !f.check_datagrams(stage, 0, sentinel_bytes))
    return false;

  count = f.view.sendmmsg_to_some(f.messages, ec);
  if (ec || count != batch_size) {
    std::cerr << "mode.oom [" << stage << " recovery] expected success,"
              << batch_size << ", got " << ec << ',' << count << '\n';
    return false;
  }
  if (!f.check_datagrams(stage, batch_size, payload.size()))
    return false;
  std::cout << "mode.oom [" << stage << "] allocation " << fail_at
            << " rejected, then sent and received " << count << '\n';
  return true;
}

bool async_failure() {
  int calls = 0;
  asio::error_code ec;
  std::size_t count = 0;
  fixture f;
  failure_point point{1};
  {
    failure_window inject(point);
    f.view.async_sendmmsg_to_some(f.messages,
        [&](asio::error_code error, std::size_t sent) {
          ++calls;
          ec = error;
          count = sent;
        });
    f.io.run();
  }
  if (calls != 1) {
    std::cerr << "mode.oom [async layout] expected 1 callback, got "
              << calls << '\n';
    return false;
  }
  return check_injection("async layout", point, ec, count) &&
         f.check_datagrams("async layout", 0, sentinel_bytes);
}

} // namespace

int main() {
  constexpr const char* stages[] = {"layout",
#if defined(ASIO_MMSG_BACKEND_REACTIVE)
                                    "headers",
#endif
                                    "buffers", "results"};
  try {
    for (std::size_t i = 0; i < std::size(stages); ++i) {
      if (!sync_failure(stages[i], i + 1))
        return 1;
    }
    return async_failure() ? 0 : 1;
  } catch (const asio::system_error& e) {
    std::cerr << "mode.oom expected socket setup and I/O to succeed, got "
              << e.code() << '\n';
    return 1;
  }
}
