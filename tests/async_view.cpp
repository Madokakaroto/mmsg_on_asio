#include <mmsg/mmsg.hpp>
#include <asio/any_io_executor.hpp>
#include <asio/bind_executor.hpp>
#include <asio/buffer.hpp>
#include <asio/io_context.hpp>
#include <asio/ip/udp.hpp>
#include <asio/strand.hpp>
#include <array>
#include <atomic>
#include <string_view>
#include <thread>
#include <type_traits>
#include <utility>
#include <vector>

namespace {

using asio::ip::udp;
using asio::mmsg::udp_mmsg_view;
using socket_t = asio::basic_datagram_socket<udp, asio::any_io_executor>;

struct state {
  int calls = 0;
  asio::error_code ec{};
  std::size_t count = 0;
};

struct handler {
  state* st = nullptr;
  void operator()(asio::error_code ec, std::size_t n) const {
    ++st->calls;
    st->ec = ec;
    st->count = n;
  }
};

// Move-only handler.
struct move_only_handler {
  state* st = nullptr;
  std::unique_ptr<int> token = std::make_unique<int>(7);
  move_only_handler() = default;
  explicit move_only_handler(state* s) : st(s) {}
  move_only_handler(move_only_handler&&) = default;
  move_only_handler& operator=(move_only_handler&&) = default;
  move_only_handler(const move_only_handler&) = delete;
  move_only_handler& operator=(const move_only_handler&) = delete;
  void operator()(asio::error_code ec, std::size_t n) {
    ++st->calls;
    st->ec = ec;
    st->count = n;
  }
};

// U01: initiation object, get_executor and a move-only handler empty batch.
int run_u01() {
  asio::io_context io;
  const udp::endpoint loopback(asio::ip::address_v4::loopback(), 0);
  socket_t s(io, loopback);
  udp_mmsg_view view(s);

  using init_t = asio::mmsg::detail::initiate_some<
      asio::mmsg::detail::kind::recv_from, udp, asio::any_io_executor>;
  init_t init{nullptr, nullptr, s.get_executor()};
  if (init.get_executor() != s.get_executor())
    return 1;

  // Empty batch through the view with a move-only handler: no callback in the
  // initiation stack, ({}, 0) after driving the context.
  state st;
  std::span<asio::mmsg::recv_from_message<udp::endpoint>> empty;
  view.async_recvmmsg_from_some(empty, move_only_handler(&st));
  if (st.calls != 0)
    return 2;
  io.run();
  if (st.calls != 1 || st.ec || st.count != 0)
    return 3;

  return 0;
}

// U02: async_sendmmsg_to_some (two overloads), loopback, lengths, invalid
// flags no-op.
int run_u02() {
  asio::io_context io;
  const udp::endpoint loopback(asio::ip::address_v4::loopback(), 0);
  socket_t sender(io, loopback);
  socket_t recv1(io, loopback);
  socket_t recv2(io, loopback);
  udp_mmsg_view view(sender);

  using sdesc = asio::mmsg::send_to_message<udp::endpoint>;
  std::array<char, 3> p1{'o', 'n', 'e'};
  std::array<char, 2> p2{'t', 'w'};
  std::array<sdesc, 2> msgs{};
  msgs[0].buffers = asio::buffer(p1);
  msgs[0].destination = recv1.local_endpoint();
  msgs[1].buffers = asio::buffer(p2);
  msgs[1].destination = recv2.local_endpoint();

  // (flags, token) overload.
  {
    state st;
    view.async_sendmmsg_to_some(msgs, 0, handler{&st});
    io.run();
    if (st.calls != 1 || st.ec || st.count != 2)
      return 1;
    if (msgs[0].bytes_transferred != 3 || msgs[1].bytes_transferred != 2)
      return 2;
  }

  std::array<char, 8> b1{};
  std::array<char, 8> b2{};
  udp::endpoint from1, from2;
  if (recv1.receive_from(asio::buffer(b1), from1) != 3)
    return 3;
  if (recv2.receive_from(asio::buffer(b2), from2) != 2)
    return 4;
  if (std::string_view(b1.data(), 3) != "one" ||
      std::string_view(b2.data(), 2) != "tw")
    return 5;

  // (token) overload.
  {
    io.restart();
    std::array<sdesc, 1> one{};
    one[0].buffers = asio::buffer(p1);
    one[0].destination = recv1.local_endpoint();
    state st;
    view.async_sendmmsg_to_some(one, handler{&st});
    io.run();
    if (st.calls != 1 || st.ec || st.count != 1)
      return 6;
    if (recv1.receive_from(asio::buffer(b1), from1) != 3)
      return 7;
  }

  // Invalid flags: callback once, nothing sent.
  {
    io.restart();
    std::array<sdesc, 1> one{};
    one[0].buffers = asio::buffer(p1);
    one[0].destination = recv1.local_endpoint();
    state st;
    view.async_sendmmsg_to_some(one, 1, handler{&st});
    io.run();
    if (st.calls != 1 || st.ec != asio::error::invalid_argument ||
        st.count != 0)
      return 8;
    recv1.non_blocking(true);
    std::array<char, 8> probe_buf{};
    udp::endpoint probe_from;
    asio::error_code probe_ec;
    recv1.receive_from(asio::buffer(probe_buf), probe_from, 0, probe_ec);
    if (probe_ec != asio::error::would_block)
      return 9;
  }

  return 0;
}

// U03: async_recvmmsg_from_some when pre-queued and suspended; temporary view can
// be destroyed.
int run_u03() {
  asio::io_context io;
  const udp::endpoint loopback(asio::ip::address_v4::loopback(), 0);
  socket_t sender(io, loopback);
  socket_t receiver(io, loopback);

  using rdesc = asio::mmsg::recv_from_message<udp::endpoint>;

  // Pre-queued.
  {
    const std::array<char, 3> payload{'p', 'r', 'e'};
    sender.send_to(asio::buffer(payload), receiver.local_endpoint());

    std::array<char, 8> storage{};
    std::array<rdesc, 1> msgs{};
    msgs[0].buffers = asio::buffer(storage);
    state st;
    {
      // Temporary view is destroyed before io.run().
      udp_mmsg_view(receiver).async_recvmmsg_from_some(msgs, handler{&st});
    }
    io.run();
    if (st.calls != 1 || st.ec || st.count != 1)
      return 1;
    if (msgs[0].bytes_transferred != 3 ||
        std::string_view(storage.data(), 3) != "pre")
      return 2;
    if (msgs[0].source != sender.local_endpoint())
      return 3;
  }

  // Suspended: post the packet after initiation.
  {
    io.restart();
    std::array<char, 8> storage{};
    std::array<rdesc, 1> msgs{};
    msgs[0].buffers = asio::buffer(storage);
    state st;
    {
      udp_mmsg_view(receiver).async_recvmmsg_from_some(msgs, 0, handler{&st});
    }
    const std::array<char, 3> payload{'s', 'u', 's'};
    asio::post(io, [&] {
      sender.send_to(asio::buffer(payload), receiver.local_endpoint());
    });
    io.run();
    if (st.calls != 1 || st.ec || st.count != 1)
      return 4;
    if (msgs[0].bytes_transferred != 3 ||
        std::string_view(storage.data(), 3) != "sus")
      return 5;
  }

  return 0;
}

// U04: plain callback, move-only handler and bind_executor(strand): success and
// error, verifying the callback runs on the given strand.
int run_u04() {
  using rdesc = asio::mmsg::recv_from_message<udp::endpoint>;

  // Plain callback + error path (invalid flags).
  {
    asio::io_context io;
    const udp::endpoint loopback(asio::ip::address_v4::loopback(), 0);
    socket_t receiver(io, loopback);
    std::array<char, 8> storage{};
    std::array<rdesc, 1> msgs{};
    msgs[0].buffers = asio::buffer(storage);
    state st;
    udp_mmsg_view(receiver).async_recvmmsg_from_some(msgs, 1, handler{&st});
    io.run();
    if (st.calls != 1 || st.ec != asio::error::invalid_argument ||
        st.count != 0)
      return 1;
  }

  // Move-only handler success.
  {
    asio::io_context io;
    const udp::endpoint loopback(asio::ip::address_v4::loopback(), 0);
    socket_t sender(io, loopback);
    socket_t receiver(io, loopback);
    const std::array<char, 2> payload{'o', 'k'};
    sender.send_to(asio::buffer(payload), receiver.local_endpoint());

    std::array<char, 8> storage{};
    std::array<rdesc, 1> msgs{};
    msgs[0].buffers = asio::buffer(storage);
    state st;
    udp_mmsg_view(receiver).async_recvmmsg_from_some(
        msgs, move_only_handler(&st));
    io.run();
    if (st.calls != 1 || st.ec || st.count != 1)
      return 2;
  }

  // bind_executor(strand): success and error run on the strand.
  {
    asio::io_context io;
    const udp::endpoint loopback(asio::ip::address_v4::loopback(), 0);
    socket_t sender(io, loopback);
    socket_t receiver(io, loopback);
    auto strand = asio::make_strand(io);
    const std::array<char, 2> payload{'s', 't'};
    sender.send_to(asio::buffer(payload), receiver.local_endpoint());

    std::array<char, 8> storage{};
    std::array<rdesc, 1> msgs{};
    msgs[0].buffers = asio::buffer(storage);
    state st;
    bool on_strand = false;
    udp_mmsg_view(receiver).async_recvmmsg_from_some(
        msgs, 0,
        asio::bind_executor(strand, [&](asio::error_code ec, std::size_t n) {
          ++st.calls;
          st.ec = ec;
          st.count = n;
          on_strand = strand.running_in_this_thread();
        }));
    io.run();
    if (st.calls != 1 || st.ec || st.count != 1)
      return 3;
    if (!on_strand)
      return 4;

    // Error inside the strand.
    io.restart();
    state st2;
    bool on_strand2 = false;
    udp_mmsg_view(receiver).async_recvmmsg_from_some(
        msgs, 1,
        asio::bind_executor(strand, [&](asio::error_code ec, std::size_t n) {
          ++st2.calls;
          st2.ec = ec;
          st2.count = n;
          on_strand2 = strand.running_in_this_thread();
        }));
    io.run();
    if (st2.calls != 1 || st2.ec != asio::error::invalid_argument ||
        st2.count != 0)
      return 5;
    if (!on_strand2)
      return 6;
  }

  return 0;
}

} // namespace

int main(int argc, char** argv) {
  if (argc != 2)
    return 2;
  const std::string_view id(argv[1]);
  if (id == "U01")
    return run_u01();
  if (id == "U02")
    return run_u02();
  if (id == "U03")
    return run_u03();
  if (id == "U04")
    return run_u04();
  return 1;
}
