#ifndef MMSG_BENCHMARK_RECEIVE_HPP
#define MMSG_BENCHMARK_RECEIVE_HPP

#include <mmsg/mmsg_types.hpp>
#include <asio/io_context.hpp>
#include <asio/ip/udp.hpp>
#include <chrono>
#include <span>

namespace mmsg_bench {

using asio::ip::udp;
using clock_type = std::chrono::steady_clock;
using recv_message = asio::mmsg::recv_from_message<udp::endpoint>;

inline constexpr std::size_t max_batch = 33;

enum class receive_path {
  stock,
  sync_some,
  async_some,
#if defined(__linux__) && !defined(__ANDROID__)
  native_batch,
#endif
};

struct receive_result {
  std::size_t count;
  clock_type::duration elapsed;
  asio::error_code ec;
};

const char* path_name(receive_path path) noexcept;
receive_result receive_batch(receive_path path, asio::io_context& io,
                             udp::socket& socket, std::span<recv_message> messages);

} // namespace mmsg_bench

#endif
