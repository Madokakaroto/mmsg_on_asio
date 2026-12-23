#include "receive.hpp"
#include <algorithm>
#include <array>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <exception>
#include <span>
#include <string_view>
#include <vector>

namespace {

using namespace mmsg_bench;

struct case_spec {
  receive_path path;
  std::size_t batch;
  std::size_t payload_size;
  std::size_t rounds;
};

struct sample {
  std::size_t datagrams = 0;
  std::size_t bytes = 0;
  clock_type::duration elapsed{};
  asio::error_code ec;
  const char* failure = nullptr;
};

bool verify_datagrams(std::span<const recv_message> messages, const udp::endpoint& sender,
                      std::span<const unsigned char> expected, std::size_t payload_size) {
  for (std::size_t i = 0; i < messages.size(); ++i) {
    const auto& message = messages[i];
    if (message.bytes_transferred != payload_size || message.source != sender ||
        (message.flags & asio::mmsg::message_truncated) != 0 ||
        std::memcmp(message.buffers.data(), expected.data() + i * payload_size, payload_size) != 0) {
      std::fprintf(stderr, "datagram %zu mismatch: expected %zu bytes from sender, "
                           "got %zu bytes, source_match=%d, flags=%d\n",
                   i, payload_size, message.bytes_transferred, message.source == sender,
                   message.flags);
      return false;
    }
  }
  return true;
}

sample run_case(const case_spec& spec) {
  sample result;
  asio::io_context io;
  const udp::endpoint loopback(asio::ip::address_v4::loopback(), 0);
  udp::socket sender(io, loopback);
  udp::socket receiver(io, loopback);
  const auto source = sender.local_endpoint();
  const auto destination = receiver.local_endpoint();
  sender.non_blocking(true);
  receiver.non_blocking(true);

  // Allow room for packet bookkeeping as well as the complete queued batch.
  const auto required_capacity = static_cast<int>(spec.batch * (spec.payload_size + 4096));
  udp::socket::receive_buffer_size queue_size(required_capacity * 2);
  receiver.set_option(queue_size, result.ec);
  if (result.ec) {
    result.failure = "set receive buffer";
    return result;
  }
  receiver.get_option(queue_size, result.ec);
  if (result.ec || queue_size.value() < required_capacity) {
    std::fprintf(stderr, "receive buffer must be at least %d bytes, got %d\n",
                 required_capacity, queue_size.value());
    result.failure = "check receive buffer";
    return result;
  }

  const auto receive_capacity = spec.payload_size + 16;
  std::vector<unsigned char> outgoing(spec.batch * spec.payload_size);
  std::vector<unsigned char> storage(spec.batch * receive_capacity);
  std::vector<recv_message> messages(spec.batch);
  for (std::size_t i = 0; i < spec.batch; ++i)
    messages[i].buffers = asio::buffer(storage.data() + i * receive_capacity, receive_capacity);

  constexpr std::size_t warmup_rounds = 3;
  for (std::size_t round = 0; round < warmup_rounds + spec.rounds; ++round) {
    for (std::size_t i = 0; i < spec.batch; ++i) {
      const auto sequence = static_cast<std::uint64_t>(round * spec.batch + i);
      auto* packet = outgoing.data() + i * spec.payload_size;
      const auto fill = static_cast<unsigned char>('a' + static_cast<int>(i % 26));
      std::fill_n(packet, spec.payload_size, fill);
      std::memcpy(packet, &sequence, sizeof(sequence));
      packet[spec.payload_size - 1] = static_cast<unsigned char>(sequence % 251);
      const auto sent = sender.send_to(asio::buffer(packet, spec.payload_size),
                                       destination, 0, result.ec);
      if (result.ec || sent != spec.payload_size) {
        result.failure = "queue datagram";
        return result;
      }
    }

    const auto batch = receive_batch(spec.path, io, receiver, messages);
    if (batch.ec || batch.count != spec.batch) {
      std::fprintf(stderr, "round %zu expected %zu datagrams, received %zu\n",
                   round, spec.batch, batch.count);
      result.ec = batch.ec;
      result.failure = "receive batch";
      return result;
    }
    if (!verify_datagrams(messages, source, outgoing, spec.payload_size)) {
      result.failure = "verify datagrams";
      return result;
    }
    if (round >= warmup_rounds) {
      result.datagrams += batch.count;
      result.bytes += batch.count * spec.payload_size;
      result.elapsed += batch.elapsed;
    }
  }
  return result;
}

bool measure(const case_spec& spec, bool quick) {
  std::array<double, 5> rates{};
  const auto samples = quick ? std::size_t{1} : rates.size();
  const auto expected_datagrams = spec.batch * spec.rounds;
  for (std::size_t i = 0; i < samples; ++i) {
    const auto result = run_case(spec);
    const auto elapsed_ns = std::chrono::duration<double, std::nano>(result.elapsed).count();
    std::printf("path=%s batch=%zu payload=%zu sample=%zu rounds=%zu "
                "datagrams=%zu bytes=%zu elapsed_ns=%.0f\n",
                path_name(spec.path), spec.batch, spec.payload_size, i + 1, spec.rounds,
                result.datagrams, result.bytes, elapsed_ns);
    if (result.failure || elapsed_ns <= 0 || result.datagrams != expected_datagrams ||
        result.bytes != expected_datagrams * spec.payload_size) {
      std::fprintf(stderr, "benchmark failed at %s (%s)\n",
                   result.failure ? result.failure : "the sample result", result.ec.message().c_str());
      return false;
    }
    rates[i] = elapsed_ns / static_cast<double>(result.datagrams);
  }
  if (!quick) {
    std::sort(rates.begin(), rates.end());
    std::printf("path=%s batch=%zu payload=%zu samples=%zu median_ns_per_datagram=%.2f\n",
                path_name(spec.path), spec.batch, spec.payload_size, samples, rates[rates.size() / 2]);
  }
  return true;
}

} // namespace

int main(int argc, char** argv) {
  const std::string_view option = argc == 2 ? argv[1] : "";
  if (option != "--quick" && option != "--baseline") {
    std::fputs("Usage: mmsg_bench --quick | --baseline\n", stderr);
    return 1;
  }

  constexpr std::array<std::size_t, 5> batch_sizes{1, 4, 16, 32, max_batch};
  constexpr std::array<std::size_t, 2> payload_sizes{64, 1200};
  constexpr auto paths = std::array{
      receive_path::stock, receive_path::sync_some, receive_path::async_some,
#if defined(__linux__) && !defined(__ANDROID__)
      receive_path::native_batch,
#endif
  };
  const bool quick = option == "--quick";
  const std::size_t rounds = quick ? 8 : 100;
  try {
    for (const auto batch : batch_sizes) {
      if (quick && (batch == 4 || batch == 16))
        continue;
      for (const auto payload : payload_sizes) {
        for (const auto path : paths) {
          if (!measure({path, batch, payload, rounds}, quick))
            return 1;
        }
      }
    }
  } catch (const std::exception& e) {
    std::fprintf(stderr, "benchmark setup failed: %s\n", e.what());
    return 1;
  }
  return 0;
}
