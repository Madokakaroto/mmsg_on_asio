#include <mmsg/detail/mmsg_ops.hpp>
#include <mmsg/detail/socket_service_bridge.hpp>
#include <asio/buffer.hpp>
#include <asio/ip/udp.hpp>
#include <cstddef>
#include <string_view>
#include <type_traits>

#if !defined(ASIO_MMSG_BACKEND_IOCP)
# error "winsock_batch.cpp is Windows IOCP only"
#endif

namespace {

using asio::ip::udp;
using asio::mmsg::detail::EC;
using asio::mmsg::detail::F;
using asio::mmsg::detail::N;

// W01: error and truncation decoding.
int run_w01() {
  using namespace asio::mmsg::detail;

  constexpr N capacity = 16;
  N bytes = 999;
  F flags = 0x7f;

  // Normal success: length taken from reported, flags cleared.
  {
    bytes = 999;
    flags = 0x7f;
    EC ec = decode_recv(0, 0, 5, capacity, bytes, flags);
    if (ec || bytes != 5 || flags != 0)
      return 1;
  }

  // WSAEMSGSIZE truncation: success, length capped to capacity, flag set.
  {
    bytes = 999;
    flags = 0x7f;
    EC ec = decode_recv(WSAEMSGSIZE, 0, 0, capacity, bytes, flags);
    if (ec || bytes != capacity || flags != asio::mmsg::message_truncated)
      return 2;
  }

  // ERROR_MORE_DATA truncation behaves the same.
  {
    bytes = 999;
    flags = 0x7f;
    EC ec = decode_recv(ERROR_MORE_DATA, 0, 0, capacity, bytes, flags);
    if (ec || bytes != capacity || flags != asio::mmsg::message_truncated)
      return 3;
  }

  // Success with MSG_PARTIAL is also a truncation.
  {
    bytes = 999;
    flags = 0x7f;
    EC ec = decode_recv(0, MSG_PARTIAL, 3, capacity, bytes, flags);
    if (ec || bytes != capacity || flags != asio::mmsg::message_truncated)
      return 4;
  }

  // Would-block is not a truncation.
  {
    bytes = 999;
    flags = 0x7f;
    EC ec = decode_recv(WSAEWOULDBLOCK, 0, 0, capacity, bytes, flags);
    if (ec != asio::error::would_block || bytes != 999 || flags != 0x7f)
      return 5;
  }

  // Unrelated errors map through win_error and are not truncated either.
  {
    bytes = 999;
    flags = 0x7f;
    EC ec = decode_recv(WSAEINVAL, 0, 0, capacity, bytes, flags);
    if (!ec || ec == asio::error::would_block || bytes != 999 ||
        flags != 0x7f)
      return 6;
  }

  // Port unreachable maps to connection_refused.
  {
    EC ec = win_error(ERROR_PORT_UNREACHABLE);
    if (ec != asio::error::connection_refused)
      return 7;
    EC blocked = win_error(WSAEWOULDBLOCK);
    if (blocked != asio::error::would_block)
      return 8;
  }

  // FI04: ERROR_NETNAME_DELETED maps to connection_reset on the
  // non-overlapping fast path (matching Asio's socket_ops.ipp).
  {
    EC ec = win_error(ERROR_NETNAME_DELETED);
    if (ec != asio::error::connection_reset)
      return 9;
    const EC expected(asio::error::connection_reset);
    if (ec.category() != expected.category() || ec.value() != expected.value())
      return 10;

    // decode_recv with the same raw code maps the same way and leaves the
    // bytes/flags sentinels untouched (it is an error, not a truncation).
    bytes = 999;
    flags = 0x7f;
    EC dec = decode_recv(ERROR_NETNAME_DELETED, 0, 0, capacity, bytes, flags);
    if (dec != asio::error::connection_reset)
      return 11;
    if (bytes != 999 || flags != 0x7f)
      return 12;
  }

  // Unrelated errors stay in the system category with their raw value.
  {
    EC ec = win_error(WSAEINVAL);
    if (ec.category() != asio::error::get_system_category() ||
        ec.value() != WSAEINVAL)
      return 13;
  }

  return 0;
}

using probe = asio::mmsg::detail::socket_probe<udp, asio::any_io_executor>;
using socket_t = asio::basic_datagram_socket<udp, asio::any_io_executor>;

template <class S>
asio::mmsg::detail::native_impl<udp>& native_of(S& s) {
  return probe::object(s).get_implementation();
}

// W02: non-overlapping win_send to two ports, verified by native receivers.
int run_w02() {
  using namespace asio::mmsg::detail;
  asio::io_context io;
  const udp::endpoint loopback(asio::ip::address_v4::loopback(), 0);
  socket_t sender(io, loopback);
  socket_t recv1(io, loopback);
  socket_t recv2(io, loopback);

  auto& sender_impl = native_of(sender);
  auto& svc = probe::object(sender).get_service();
  asio::error_code ec;
  svc.native_non_blocking(sender_impl, true, ec);
  if (ec)
    return 1;

  std::array<char, 4> payload{'a', 'b', 'c', 'd'};
  WSABUF buf{};
  buf.buf = payload.data();
  buf.len = static_cast<ULONG>(payload.size());
  N bytes = 0;

  const auto dest1 = recv1.local_endpoint();
  const auto dest2 = recv2.local_endpoint();
  if (win_send(sender_impl.socket_, &buf, 1, &dest1, bytes))
    return 2;
  if (bytes != payload.size())
    return 3;
  if (win_send(sender_impl.socket_, &buf, 1, &dest2, bytes))
    return 4;
  if (bytes != payload.size())
    return 5;

  // Native receivers see the exact payloads.
  std::array<char, 4> out1{};
  std::array<char, 4> out2{};
  udp::endpoint from1, from2;
  if (recv1.receive_from(asio::buffer(out1), from1) != payload.size())
    return 6;
  if (recv2.receive_from(asio::buffer(out2), from2) != payload.size())
    return 7;
  if (out1 != payload || out2 != payload)
    return 8;
  if (from1 != sender.local_endpoint() || from2 != sender.local_endpoint())
    return 9;

  return 0;
}

// W03: win_recv on a native non-blocking socket: empty read, normal packet,
// short slot, and source written to the private endpoint.
int run_w03() {
  using namespace asio::mmsg::detail;
  asio::io_context io;
  const udp::endpoint loopback(asio::ip::address_v4::loopback(), 0);
  socket_t sender(io, loopback);
  socket_t receiver(io, loopback);

  auto& receiver_impl = native_of(receiver);
  auto& svc = probe::object(receiver).get_service();
  asio::error_code ec;
  svc.native_non_blocking(receiver_impl, true, ec);
  if (ec)
    return 1;
  auto& sender_impl = native_of(sender);
  svc.native_non_blocking(sender_impl, true, ec);
  if (ec)
    return 2;

  std::array<char, 8> storage{};
  WSABUF buf{};
  buf.buf = storage.data();
  buf.len = static_cast<ULONG>(storage.size());
  N bytes = 0;
  F flags = 99;
  udp::endpoint source;

  // Empty read: would_block, nothing written.
  if (win_recv(receiver_impl.socket_, &buf, 1, &source, 64, bytes, flags) !=
      asio::error::would_block)
    return 3;

  // Normal packet.
  const std::array<char, 5> payload{'h', 'e', 'l', 'l', 'o'};
  sender.send_to(asio::buffer(payload), receiver.local_endpoint());
  bytes = 0;
  flags = 99;
  if (win_recv(receiver_impl.socket_, &buf, 1, &source, 64, bytes, flags))
    return 4;
  if (bytes != payload.size() || flags != 0)
    return 5;
  if (source != sender.local_endpoint())
    return 6;
  if (std::string_view(storage.data(), payload.size()) !=
      std::string_view(payload.data(), payload.size()))
    return 7;

  // Short slot: truncation reports the slot capacity and the truncated flag.
  const std::array<char, 6> big{'1', '2', '3', '4', '5', '6'};
  sender.send_to(asio::buffer(big), receiver.local_endpoint());
  buf.len = 3;
  bytes = 0;
  flags = 99;
  source = udp::endpoint{};
  if (win_recv(receiver_impl.socket_, &buf, 1, &source, 64, bytes, flags))
    return 8;
  if (bytes != 3 || flags != asio::mmsg::message_truncated)
    return 9;
  if (source != sender.local_endpoint())
    return 10;

  return 0;
}

// W04: try_native/try_batch real batch exchange; a blocked second slot still
// yields ({},1); finish_prefix clears the error when one item completed.
int run_w04() {
  using namespace asio::mmsg::detail;
  asio::io_context io;
  const udp::endpoint loopback(asio::ip::address_v4::loopback(), 0);
  socket_t sender(io, loopback);
  socket_t receiver(io, loopback);

  auto& sender_impl = native_of(sender);
  auto& receiver_impl = native_of(receiver);
  auto& svc = probe::object(sender).get_service();
  asio::error_code ec;
  svc.native_non_blocking(sender_impl, true, ec);
  if (ec)
    return 1;
  svc.native_non_blocking(receiver_impl, true, ec);
  if (ec)
    return 2;

  // Batch send two datagrams to two destinations.
  socket_t recv1(io, loopback);
  socket_t recv2(io, loopback);
  using sdesc = asio::mmsg::send_to_message<udp::endpoint>;
  std::array<char, 3> p1{'o', 'n', 'e'};
  std::array<char, 2> p2{'t', 'w'};
  std::array<sdesc, 2> sends{};
  sends[0].buffers = asio::buffer(p1);
  sends[0].destination = recv1.local_endpoint();
  sends[1].buffers = asio::buffer(p2);
  sends[1].destination = recv2.local_endpoint();

  small_mmsg_list list;
  batch_result<kind::send_to> out;
  auto res = try_batch<kind::send_to>(sender_impl.socket_,
                                      std::span<sdesc>(sends), list, out);
  if (res.ec || res.count != 2)
    return 3;
  out.commit(std::span<sdesc>(sends), res.count);
  if (sends[0].bytes_transferred != 3 || sends[1].bytes_transferred != 2)
    return 4;

  std::array<char, 8> b1{};
  std::array<char, 8> b2{};
  udp::endpoint from1, from2;
  if (recv1.receive_from(asio::buffer(b1), from1) != 3)
    return 5;
  if (recv2.receive_from(asio::buffer(b2), from2) != 2)
    return 6;
  if (b1[0] != 'o' || b1[2] != 'e' || b2[0] != 't' || b2[1] != 'w')
    return 7;

  // Batch receive queued packets, then a second slot blocks -> ({}, k).
  sender.send_to(asio::buffer(p1), receiver.local_endpoint());
  using rdesc = asio::mmsg::recv_from_message<udp::endpoint>;
  std::array<char, 8> rbuf1{};
  std::array<char, 8> rbuf2{};
  std::array<rdesc, 2> recvs{};
  recvs[0].buffers = asio::buffer(rbuf1);
  recvs[1].buffers = asio::buffer(rbuf2);

  small_mmsg_list rlist;
  batch_result<kind::recv_from> rout;
  auto rres = try_batch<kind::recv_from>(receiver_impl.socket_,
                                         std::span<rdesc>(recvs), rlist, rout);
  if (rres.ec || rres.count != 1)
    return 8;
  rout.commit(std::span<rdesc>(recvs), rres.count);
  if (recvs[0].bytes_transferred != 3 || recvs[0].source != sender.local_endpoint())
    return 9;

  // finish_prefix(1, non-blocking error) still clears the error.
  auto cleared = finish_prefix(1, asio::error::invalid_argument);
  if (cleared.ec || cleared.count != 1)
    return 10;

  return 0;
}

} // namespace

int main(int argc, char** argv) {
  if (argc != 2)
    return 2;
  const std::string_view id(argv[1]);
  if (id == "W01")
    return run_w01();
  if (id == "W02")
    return run_w02();
  if (id == "W03")
    return run_w03();
  if (id == "W04")
    return run_w04();
  return 1;
}
