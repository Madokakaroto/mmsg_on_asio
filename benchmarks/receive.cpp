#include "receive.hpp"
#include <mmsg/mmsg_socket_view.hpp>
#include <asio/steady_timer.hpp>
#include <thread>

#if defined(__linux__) && !defined(__ANDROID__)
# include <array>
# include <cerrno>
# include <sys/socket.h>
# include <sys/uio.h>
#endif

namespace mmsg_bench {
namespace {

constexpr auto receive_timeout = std::chrono::seconds(2);

bool retry_receive(asio::error_code& ec, clock_type::time_point deadline) {
  if (ec != asio::error::would_block && ec != asio::error::try_again &&
      ec != asio::error::interrupted)
    return false;
  if (clock_type::now() >= deadline) {
    ec = asio::error::timed_out;
    return false;
  }
  std::this_thread::yield();
  return true;
}

receive_result run_stock(udp::socket& socket, std::span<recv_message> messages) {
  const auto start = clock_type::now();
  const auto deadline = start + receive_timeout;
  asio::error_code ec;
  std::size_t count = 0;
  while (count < messages.size()) {
    auto& message = messages[count];
    const auto n = socket.receive_from(message.buffers, message.source, 0, ec);
    if (!ec) {
      message.bytes_transferred = n;
      ++count;
    } else if (!retry_receive(ec, deadline)) {
      break;
    }
  }
  return {count, clock_type::now() - start, ec};
}

receive_result run_sync_some(udp::socket& socket, std::span<recv_message> messages) {
  asio::mmsg::udp_mmsg_view view(socket);
  const auto start = clock_type::now();
  const auto deadline = start + receive_timeout;
  asio::error_code ec;
  std::size_t count = 0;
  while (count < messages.size()) {
    const auto n = view.recvmmsg_from_some(messages.subspan(count), ec);
    count += n;
    if (n == 0 && !retry_receive(ec, deadline))
      break;
  }
  return {count, clock_type::now() - start, ec};
}

receive_result run_async_some(asio::io_context& io, udp::socket& socket,
                              std::span<recv_message> messages) {
  io.restart();
  asio::mmsg::udp_mmsg_view view(socket);
  asio::error_code ec;
  std::size_t count = 0;
  bool timed_out = false;
  clock_type::time_point finished;
  asio::steady_timer deadline(io, receive_timeout);
  deadline.async_wait([&](asio::error_code timer_error) {
    if (!timer_error) {
      timed_out = true;
      asio::error_code ignored;
      socket.cancel(ignored);
    }
  });

  auto receive_next = [&](auto& next) -> void {
    view.async_recvmmsg_from_some(messages.subspan(count),
        [&](asio::error_code received_error, std::size_t n) {
          count += n;
          ec = received_error;
          if (!timed_out && !ec && n != 0 && count < messages.size()) {
            next(next);
          } else {
            finished = clock_type::now();
            deadline.cancel();
          }
        });
  };

  const auto start = clock_type::now();
  finished = start;
  receive_next(receive_next);
  io.run();
  if (timed_out)
    ec = asio::error::timed_out;
  return {count, finished - start, ec};
}

#if defined(__linux__) && !defined(__ANDROID__)
receive_result run_native_batch(udp::socket& socket, std::span<recv_message> messages) {
  std::array<iovec, max_batch> segments{};
  std::array<mmsghdr, max_batch> headers{};
  if (messages.size() > headers.size())
    return {0, {}, asio::error::invalid_argument};
  for (std::size_t i = 0; i < messages.size(); ++i) {
    auto& message = messages[i];
    segments[i] = {message.buffers.data(), message.buffers.size()};
    headers[i].msg_hdr.msg_name = message.source.data();
    headers[i].msg_hdr.msg_namelen = static_cast<socklen_t>(message.source.capacity());
    headers[i].msg_hdr.msg_iov = &segments[i];
    headers[i].msg_hdr.msg_iovlen = 1;
  }

  const auto start = clock_type::now();
  const auto deadline = start + receive_timeout;
  asio::error_code ec;
  std::size_t count = 0;
  while (count < messages.size()) {
    const auto remaining = static_cast<unsigned int>(messages.size() - count);
    const int n = ::recvmmsg(socket.native_handle(), headers.data() + count,
                             remaining, MSG_DONTWAIT, nullptr);
    if (n > 0) {
      ec.clear();
      const auto end = count + static_cast<std::size_t>(n);
      for (; count < end; ++count) {
        const auto& header = headers[count];
        auto& message = messages[count];
        message.source.resize(header.msg_hdr.msg_namelen);
        message.bytes_transferred = header.msg_len;
        message.flags = header.msg_hdr.msg_flags;
      }
    } else {
      ec = n < 0 ? asio::error_code(errno, asio::error::get_system_category())
                 : asio::error::would_block;
      if (!retry_receive(ec, deadline))
        break;
    }
  }
  return {count, clock_type::now() - start, ec};
}
#endif

} // namespace

const char* path_name(receive_path path) noexcept {
  switch (path) {
  case receive_path::stock: return "asio.receive_from";
  case receive_path::sync_some: return "mmsg.recvmmsg_from_some";
  case receive_path::async_some: return "mmsg.async_recvmmsg_from_some";
#if defined(__linux__) && !defined(__ANDROID__)
  case receive_path::native_batch: return "linux.recvmmsg";
#endif
  }
  return "unknown";
}

receive_result receive_batch(receive_path path, asio::io_context& io,
                             udp::socket& socket, std::span<recv_message> messages) {
  switch (path) {
  case receive_path::stock: return run_stock(socket, messages);
  case receive_path::sync_some: return run_sync_some(socket, messages);
  case receive_path::async_some: return run_async_some(io, socket, messages);
#if defined(__linux__) && !defined(__ANDROID__)
  case receive_path::native_batch: return run_native_batch(socket, messages);
#endif
  }
  return {0, {}, asio::error::invalid_argument};
}

} // namespace mmsg_bench
