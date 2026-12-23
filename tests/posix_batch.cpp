#include <mmsg/detail/mmsg_ops.hpp>
#include <mmsg/detail/socket_service_bridge.hpp>
#include <asio/any_io_executor.hpp>
#include <asio/buffer.hpp>
#include <asio/io_context.hpp>
#include <asio/ip/udp.hpp>
#include <array>
#include <cstdio>
#include <cstring>
#include <string_view>
#include <vector>

#if !defined(ASIO_MMSG_BACKEND_REACTIVE)
# error "posix_batch.cpp is Linux/Android epoll only"
#endif

namespace {

using asio::ip::udp;
using asio::mmsg::detail::batch_result;
using asio::mmsg::detail::kind;
using asio::mmsg::detail::small_mmsg_list;
using asio::mmsg::detail::socket_probe;
using asio::mmsg::detail::try_batch;
using socket_t = asio::basic_datagram_socket<udp, asio::any_io_executor>;

template <class S>
asio::mmsg::detail::native_impl<udp>& native_of(S& s) {
  return socket_probe<udp, asio::any_io_executor>::object(s)
      .get_implementation();
}

// P01: fill_header zeroes the header and sets iov/address fields.
int run_p01() {
  using namespace asio::mmsg::detail;
  std::array<char, 8> storage{};
  std::array<::iovec, 2> iov{
      ::iovec{storage.data(), 3}, ::iovec{storage.data() + 3, 5}};

  // send_to: destination address used; stale output fields cleared.
  {
    using vec = std::vector<asio::const_buffer>;
    using desc = asio::mmsg::send_to_message<udp::endpoint, vec>;
    desc msg{};
    msg.buffers = {asio::const_buffer(storage.data(), 3),
                   asio::const_buffer(storage.data() + 3, 5)};
    msg.destination = udp::endpoint(asio::ip::address_v4::loopback(), 1234);
    batch_result<kind::send_to> out;
    if (!out.reset(1)) {
      std::fprintf(stderr, "P01 [send_to] expected reset success, "
                           "got allocation failure\n");
      return 8;
    }
    ::mmsghdr h{};
    h.msg_len = 777;
    h.msg_hdr.msg_flags = 99;
    slot_layout slot{};
    slot.segments = 2;
    fill_header<kind::send_to>(h, msg, slot, iov.data(), out[0]);
    if (h.msg_len != 0 || h.msg_hdr.msg_flags != 0)
      return 1;
    if (h.msg_hdr.msg_iov != iov.data() || h.msg_hdr.msg_iovlen != 2)
      return 2;
    if (h.msg_hdr.msg_name != msg.destination.data() ||
        h.msg_hdr.msg_namelen != msg.destination.size())
      return 3;
  }

  // recv_from: address points at the staged source, not msgs[i].source.
  {
    using mvec = std::vector<asio::mutable_buffer>;
    using desc = asio::mmsg::recv_from_message<udp::endpoint, mvec>;
    desc msg{};
    msg.buffers = {asio::mutable_buffer(storage.data(), 3),
                   asio::mutable_buffer(storage.data() + 3, 5)};
    batch_result<kind::recv_from> out;
    if (!out.reset(1)) {
      std::fprintf(stderr, "P01 [recv_from] expected reset success, "
                           "got allocation failure\n");
      return 9;
    }
    ::mmsghdr h{};
    slot_layout slot{};
    slot.segments = 2;
    fill_header<kind::recv_from>(h, msg, slot, iov.data(), out[0]);
    if (h.msg_hdr.msg_name != out[0].source().data())
      return 4;
    if (h.msg_hdr.msg_name == msg.source.data())
      return 5;
    if (h.msg_hdr.msg_namelen != out[0].source().capacity())
      return 6;
  }

  // Connected send: no address.
  {
    using vec = std::vector<asio::const_buffer>;
    using desc = asio::mmsg::send_message<vec>;
    desc msg{};
    msg.buffers = {asio::const_buffer(storage.data(), 3)};
    batch_result<kind::send> out;
    if (!out.reset(1)) {
      std::fprintf(stderr, "P01 [send] expected reset success, "
                           "got allocation failure\n");
      return 10;
    }
    ::mmsghdr h{};
    h.msg_hdr.msg_name = storage.data();
    h.msg_hdr.msg_namelen = 42;
    slot_layout slot{};
    slot.segments = 1;
    fill_header<kind::send>(h, msg, slot, iov.data(), out[0]);
    if (h.msg_hdr.msg_name != nullptr || h.msg_hdr.msg_namelen != 0)
      return 7;
  }

  return 0;
}

// P02: posix_batch empty read, two queued packets in one call, bad fd.
int run_p02() {
  using namespace asio::mmsg::detail;
  asio::io_context io;
  const udp::endpoint loopback(asio::ip::address_v4::loopback(), 0);
  socket_t sender(io, loopback);
  socket_t receiver(io, loopback);
  auto& receiver_impl = native_of(receiver);

  // Empty read on a non-blocking socket returns would_block.
  {
    char storage[8]{};
    ::iovec iov{storage, sizeof(storage)};
    ::mmsghdr h{};
    h.msg_hdr.msg_iov = &iov;
    h.msg_hdr.msg_iovlen = 1;
    receiver.native_non_blocking(true);
    auto res = posix_batch(receiver_impl.socket_, true, &h, 1);
    if (res.ec != asio::error::would_block || res.count != 0)
      return 1;
  }

  // Two queued packets are read in one recvmmsg call.
  {
    const std::array<char, 3> p1{'a', 'b', 'c'};
    const std::array<char, 2> p2{'d', 'e'};
    sender.send_to(asio::buffer(p1), receiver.local_endpoint());
    sender.send_to(asio::buffer(p2), receiver.local_endpoint());

    char s1[8]{};
    char s2[8]{};
    ::iovec iovs[2]{{s1, sizeof(s1)}, {s2, sizeof(s2)}};
    ::mmsghdr h[2]{};
    h[0].msg_hdr.msg_iov = &iovs[0];
    h[0].msg_hdr.msg_iovlen = 1;
    h[1].msg_hdr.msg_iov = &iovs[1];
    h[1].msg_hdr.msg_iovlen = 1;
    auto res = posix_batch(receiver_impl.socket_, true, h, 2);
    if (res.ec || res.count != 2)
      return 2;
    if (h[0].msg_len != 3 || h[1].msg_len != 2)
      return 3;
    if (std::memcmp(s1, p1.data(), 3) != 0 || std::memcmp(s2, p2.data(), 2) != 0)
      return 4;
  }

  // An invalid fd reports an error without a positive count.
  {
    char storage[8]{};
    ::iovec iov{storage, sizeof(storage)};
    ::mmsghdr h{};
    h.msg_hdr.msg_iov = &iov;
    h.msg_hdr.msg_iovlen = 1;
    auto res = posix_batch(static_cast<asio::detail::socket_type>(-1), true,
                           &h, 1);
    if (!res.ec || res.count != 0)
      return 5;
  }

  // FI05: non-negative return decoding, a non-empty request that returns 0
  // makes no progress (would_block, 0); an empty request is a successful
  // zero-datagram completion; positive counts are successes.
  {
    auto zero_nonempty = posix_nonnegative(0, 1);
    if (zero_nonempty.ec != asio::error::would_block ||
        zero_nonempty.count != 0)
      return 6;

    auto zero_empty = posix_nonnegative(0, 0);
    if (zero_empty.ec || zero_empty.count != 0)
      return 7;

    auto one = posix_nonnegative(1, 1);
    if (one.ec || one.count != 1)
      return 8;

    auto two = posix_nonnegative(2, 2);
    if (two.ec || two.count != 2)
      return 9;
  }

  return 0;
}

// P03: sending via try_native/try_batch; descriptors unchanged before commit.
int run_p03() {
  using namespace asio::mmsg::detail;
  asio::io_context io;
  const udp::endpoint loopback(asio::ip::address_v4::loopback(), 0);
  socket_t sender(io, loopback);
  socket_t recv1(io, loopback);
  socket_t recv2(io, loopback);
  auto& sender_impl = native_of(sender);
  sender_impl.state_ |= asio::detail::socket_ops::non_blocking;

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
    return 1;

  // Before commit the descriptors are untouched.
  if (sends[0].bytes_transferred != 0 || sends[1].bytes_transferred != 0)
    return 2;
  if (out[0].bytes != 3 || out[1].bytes != 2)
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

  return 0;
}

// P04: receive, truncation and segment-limit prefix handling.
int run_p04() {
  using namespace asio::mmsg::detail;
  asio::io_context io;
  const udp::endpoint loopback(asio::ip::address_v4::loopback(), 0);
  socket_t sender(io, loopback);
  socket_t receiver(io, loopback);
  auto& receiver_impl = native_of(receiver);
  receiver_impl.state_ |= asio::detail::socket_ops::non_blocking;

  // Normal packet and oversized packet in the same batch.
  {
    const std::array<char, 4> normal{'n', 'o', 'r', 'm'};
    const std::array<char, 10> big{'0', '1', '2', '3', '4',
                                   '5', '6', '7', '8', '9'};
    sender.send_to(asio::buffer(normal), receiver.local_endpoint());
    sender.send_to(asio::buffer(big), receiver.local_endpoint());

    using rdesc = asio::mmsg::recv_from_message<udp::endpoint>;
    std::array<char, 8> r1{};
    std::array<char, 4> r2{};
    std::array<char, 8> r3{};
    std::array<rdesc, 3> recvs{};
    std::fill(recvs.begin(), recvs.end(), rdesc{});
    recvs[0].buffers = asio::buffer(r1);
    recvs[1].buffers = asio::buffer(r2);
    recvs[2].buffers = asio::buffer(r3);

    small_mmsg_list list;
    batch_result<kind::recv_from> out;
    auto res = try_batch<kind::recv_from>(receiver_impl.socket_,
                                          std::span<rdesc>(recvs), list, out);
    if (res.ec || res.count != 2)
      return 1;
    out.commit(std::span<rdesc>(recvs), res.count);

    if (recvs[0].bytes_transferred != 4 || recvs[0].flags != 0)
      return 2;
    if (recvs[0].source != sender.local_endpoint())
      return 3;
    if (std::string_view(r1.data(), 4) != "norm")
      return 4;

    if (recvs[1].bytes_transferred != 4 ||
        recvs[1].flags != asio::mmsg::message_truncated)
      return 5;
    if (recvs[1].source != sender.local_endpoint())
      return 6;

    // The third slot was never touched.
    if (recvs[2].bytes_transferred != 0 || recvs[2].flags != 0 ||
        recvs[2].source != udp::endpoint{})
      return 7;
  }

  // A first descriptor with more segments than the limit fails the step, while
  // a later oversized descriptor leaves the valid prefix untouched.
  {
    const std::size_t limit = segment_limit();
    if (limit == 0)
      return 8;

    using mvec = std::vector<asio::mutable_buffer>;
    using rdesc = asio::mmsg::recv_from_message<udp::endpoint, mvec>;
    std::vector<char> storage(limit + 2, 0);
    std::vector<asio::mutable_buffer> too_many;
    too_many.reserve(limit + 1);
    for (std::size_t i = 0; i <= limit; ++i)
      too_many.emplace_back(storage.data() + i, 1);

    // First item over the limit: invalid_argument, 0.
    {
      std::array<rdesc, 1> recvs{};
      recvs[0].buffers = too_many;
      small_mmsg_list list;
      batch_result<kind::recv_from> out;
      auto step = prepare_batch<kind::recv_from>(
          std::span<rdesc>(recvs), list, out);
      if (step.ec != asio::error::invalid_argument || step.limit != 0)
        return 9;
    }

    // A valid first item followed by an oversized second item: only the valid
    // prefix is prepared and sent.
    {
      const std::array<char, 2> payload{'o', 'k'};
      sender.send_to(asio::buffer(payload), receiver.local_endpoint());
      std::array<rdesc, 2> recvs{};
      std::array<char, 8> r1{};
      recvs[0].buffers = {asio::mutable_buffer(r1.data(), r1.size())};
      recvs[1].buffers = too_many;

      small_mmsg_list list;
      batch_result<kind::recv_from> out;
      auto res = try_batch<kind::recv_from>(receiver_impl.socket_,
                                            std::span<rdesc>(recvs), list, out);
      if (res.ec || res.count != 1)
        return 10;
      out.commit(std::span<rdesc>(recvs), res.count);
      if (recvs[0].bytes_transferred != 2 ||
          std::string_view(r1.data(), 2) != "ok")
        return 11;
      if (recvs[1].bytes_transferred != 0)
        return 12;
    }
  }

  return 0;
}

} // namespace

int main(int argc, char** argv) {
  if (argc != 2)
    return 2;
  const std::string_view id(argv[1]);
  if (id == "P01")
    return run_p01();
  if (id == "P02")
    return run_p02();
  if (id == "P03")
    return run_p03();
  if (id == "P04")
    return run_p04();
  return 1;
}
