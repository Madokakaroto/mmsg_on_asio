#include <mmsg/mmsg.hpp>
#include "../support.hpp"
#include <asio/buffer.hpp>
#include <asio/io_context.hpp>
#include <asio/ip/udp.hpp>
#include <asio/system_error.hpp>
#include <array>
#include <cstddef>
#include <iostream>

namespace {

struct registration_failure {
  const int* marker;
};

struct throwing_slot {
  int& registrations;

  bool is_connected() const noexcept { return true; }

  template <class T, class... Args>
  T& emplace(Args&&...) {
    ++registrations;
    throw registration_failure{&registrations};
  }
};

struct handler {
  using cancellation_slot_type = throwing_slot;
  using allocator_type = mmsg_test::tracking_allocator<char>;

  cancellation_slot_type get_cancellation_slot() const noexcept {
    return {registrations};
  }
  allocator_type get_allocator() const noexcept {
    return allocator_type(&allocations);
  }
  void operator()(asio::error_code, std::size_t) const { ++callbacks; }

  int& registrations;
  int& callbacks;
  mmsg_test::allocation_log& allocations;
};

bool run() {
  using asio::ip::udp;
  int registrations = 0;
  int callbacks = 0;
  mmsg_test::allocation_log allocations;
  const udp::endpoint sentinel_source(asio::ip::address_v4::loopback(), 1);
  constexpr std::size_t sentinel_bytes = 71;
  constexpr asio::socket_base::message_flags sentinel_flags = 17;
  constexpr std::array<char, 3> sentinel_payload{'-', '-', '-'};
  constexpr std::array<char, 3> payload{'o', 'k', '!'};
  std::array<char, payload.size()> storage = sentinel_payload;
  std::array<asio::mmsg::recv_from_message<udp::endpoint>, 1> rx{
      {{asio::buffer(storage), sentinel_source, sentinel_bytes, sentinel_flags}}};

  int recovery_calls = 0;
  asio::error_code recovery_error;
  std::size_t recovery_count = 0;
  asio::io_context io;
  const udp::endpoint loopback(asio::ip::address_v4::loopback(), 0);
  udp::socket sender(io, loopback);
  udp::socket receiver(io, loopback);
  asio::mmsg::udp_mmsg_view view(receiver);
  bool same_exception = false;
  try {
    // An empty queue reaches cancellation registration before kernel submission.
    view.async_recvmmsg_from_some(rx, handler{registrations, callbacks, allocations});
  } catch (const registration_failure& e) {
    same_exception = e.marker == &registrations;
  }

  io.poll();
  const auto targets = allocations.target_seqs_from(1);
  const bool released = targets.size() == 1 && allocations.is_freed(targets[0]);
  const bool balanced = allocations.balanced();
  if (!same_exception || registrations != 1 || callbacks != 0 ||
      !released || !balanced) {
    std::cerr << "mode.rollback [registration] expected original_exception=1 "
                 "registrations=1 callbacks=0 target_allocations=1 "
                 "released=1 balanced=1, got original_exception="
              << same_exception << " registrations=" << registrations
              << " callbacks=" << callbacks << " target_allocations="
              << targets.size() << " released=" << released
              << " balanced=" << balanced << '\n';
    return false;
  }
  if (rx[0].bytes_transferred != sentinel_bytes ||
      rx[0].flags != sentinel_flags || rx[0].source != sentinel_source ||
      storage != sentinel_payload) {
    std::cerr << "mode.rollback [registration] expected bytes="
              << sentinel_bytes << " flags=" << sentinel_flags << " source="
              << sentinel_source << " payload=---, got bytes="
              << rx[0].bytes_transferred << " flags=" << rx[0].flags
              << " source=" << rx[0].source << " payload=" << storage[0]
              << storage[1] << storage[2] << '\n';
    return false;
  }

  io.restart();
  view.async_recvmmsg_from_some(rx,
      [&](asio::error_code ec, std::size_t count) {
        ++recovery_calls;
        recovery_error = ec;
        recovery_count = count;
      });
  const auto sent = sender.send_to(asio::buffer(payload), receiver.local_endpoint());
  io.run();
  const auto source = sender.local_endpoint();
  if (sent != payload.size() || recovery_calls != 1 || callbacks != 0 ||
      recovery_error || recovery_count != 1 ||
      rx[0].bytes_transferred != payload.size() || rx[0].flags != 0 ||
      rx[0].source != source || storage != payload) {
    std::cerr << "mode.rollback [recovery] expected sent=3 callbacks=1 "
                 "old_callbacks=0 result=(success,1) bytes=3 flags=0 payload=ok! "
                 "source=" << source << ", got sent=" << sent
              << " callbacks=" << recovery_calls << " old_callbacks=" << callbacks
              << " result=(" << recovery_error << ',' << recovery_count
              << ") bytes=" << rx[0].bytes_transferred << " flags=" << rx[0].flags
              << " payload=" << storage[0] << storage[1] << storage[2]
              << " source=" << rx[0].source << '\n';
    return false;
  }
  std::cout << "mode.rollback original exception and allocation release "
               "verified, then received one datagram on the same socket\n";
  return true;
}

} // namespace

int main() {
  try {
    return run() ? 0 : 1;
  } catch (const asio::system_error& e) {
    std::cerr << "mode.rollback expected socket setup and I/O to succeed, got "
              << e.code() << '\n';
    return 1;
  }
}
