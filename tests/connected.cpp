#include <mmsg/mmsg.hpp>
#include <mmsg/detail/socket_service_bridge.hpp>
#include "support.hpp"

#include <asio/any_io_executor.hpp>
#include <asio/buffer.hpp>
#include <asio/io_context.hpp>
#include <asio/ip/udp.hpp>
#include <array>
#include <cstddef>
#include <cstdio>
#include <cstring>
#include <span>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <vector>

namespace {

using asio::ip::udp;
using asio::mmsg::udp_mmsg_view;
using socket_t = asio::basic_datagram_socket<udp, asio::any_io_executor>;
using send_desc = asio::mmsg::send_message<>;
using recv_desc = asio::mmsg::recv_message<>;
using send_vec = asio::mmsg::send_message<std::vector<asio::const_buffer>>;
using recv_vec = asio::mmsg::recv_message<std::vector<asio::mutable_buffer>>;

// FI02: buffer proxies with implicit conversion only (no data/size).
struct const_proxy {
  asio::const_buffer b;
  operator asio::const_buffer() const noexcept { return b; }
};
struct mutable_proxy {
  asio::mutable_buffer b;
  operator asio::mutable_buffer() const noexcept { return b; }
};
// A read-only proxy is not a mutable buffer sequence, so recv must reject it.
static_assert(!asio::is_mutable_buffer_sequence<std::array<const_proxy, 2>>::value);
static_assert(asio::is_const_buffer_sequence<std::array<const_proxy, 2>>::value);
static_assert(asio::is_mutable_buffer_sequence<std::array<mutable_proxy, 2>>::value);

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

// Connected pair: both sockets bound and connected to each other.
struct connected_pair {
  asio::io_context io;
  udp::endpoint loopback{asio::ip::address_v4::loopback(), 0};
  socket_t a{io, loopback};
  socket_t b{io, loopback};

  connected_pair() {
    a.connect(b.local_endpoint());
    b.connect(a.local_endpoint());
  }
};

// C01: some<send> and the four synchronous send overloads.
int run_c01() {
  // send_to_message is rejected at compile time for kind::send.
  static_assert(!asio::mmsg::detail::message_range<
                asio::mmsg::detail::kind::send, udp,
                std::array<asio::mmsg::send_to_message<udp::endpoint>, 1>&>);
  static_assert(asio::mmsg::detail::message_range<
                asio::mmsg::detail::kind::send, udp,
                std::array<send_desc, 1>&>);

  connected_pair p;
  udp_mmsg_view send_view(p.a);
  udp_mmsg_view recv_view(p.b);

  std::array<char, 3> p1{'o', 'n', 'e'};
  std::array<char, 3> p2{'t', 'w', 'o'};
  std::array<send_desc, 2> tx{};
  tx[0].buffers = asio::buffer(p1);
  tx[1].buffers = asio::buffer(p2);

  // (flags, ec) overload.
  {
    asio::error_code ec = asio::error::invalid_argument;
    auto n = send_view.sendmmsg_some(tx, 0, ec);
    if (ec || n != 2)
      return 1;
    if (tx[0].bytes_transferred != 3 || tx[1].bytes_transferred != 3)
      return 2;
  }

  std::array<char, 4> r1{};
  std::array<char, 4> r2{};
  std::array<recv_desc, 2> rx{};
  rx[0].buffers = asio::buffer(r1);
  rx[1].buffers = asio::buffer(r2);
  asio::error_code rec_ec;
  auto m = recv_view.recvmmsg_some(rx, rec_ec);
  if (rec_ec || m != 2)
    return 3;
  if (std::string_view(r1.data(), 3) != "one" ||
      std::string_view(r2.data(), 3) != "two")
    return 4;

  // (ec) and () overloads.
  {
    std::array<send_desc, 1> one{};
    one[0].buffers = asio::buffer(p1);
    asio::error_code ec;
    if (send_view.sendmmsg_some(one, ec) != 1 || ec)
      return 5;
    if (recv_view.recvmmsg_some(rx, ec) != 1 || ec)
      return 6;
    if (send_view.sendmmsg_some(one) != 1)
      return 7;
    if (recv_view.recvmmsg_some(rx) != 1)
      return 8;
  }

  // Throwing version reports non-zero flags precisely.
  {
    std::array<send_desc, 1> one{};
    one[0].buffers = asio::buffer(p1);
    bool threw = false;
    try {
      (void)send_view.sendmmsg_some(one, 1);
    } catch (const asio::system_error& e) {
      threw = (e.code() == asio::error::invalid_argument);
    }
    if (!threw)
      return 9;
  }

  return 0;
}

// C02: some<recv> and the four synchronous receive overloads.
int run_c02() {
  connected_pair p;
  udp_mmsg_view send_view(p.a);
  udp_mmsg_view recv_view(p.b);

  // 1 packet into 32 slots with dirty pre-set flags.
  {
    const std::array<char, 2> payload{'o', 'k'};
    std::array<send_desc, 1> tx{};
    tx[0].buffers = asio::buffer(payload);
    asio::error_code ec;
    if (send_view.sendmmsg_some(tx, ec) != 1 || ec)
      return 1;

    std::array<std::array<char, 8>, 32> storage{};
    std::array<recv_desc, 32> rx{};
    for (std::size_t i = 0; i < rx.size(); ++i) {
      rx[i].buffers = asio::buffer(storage[i]);
      rx[i].flags = 77;
      rx[i].bytes_transferred = 999;
    }
    auto n = recv_view.recvmmsg_some(rx, ec);
    if (ec || n != 1)
      return 2;
    if (rx[0].bytes_transferred != 2 || rx[0].flags != 0)
      return 3;
    // Remaining slots keep their sentinels.
    if (rx[1].bytes_transferred != 999 || rx[1].flags != 77)
      return 4;
  }

  // Oversized packet is truncated, and a later normal packet clears flags.
  {
    const std::array<char, 9> big{'0', '1', '2', '3', '4',
                                  '5', '6', '7', '8'};
    std::array<send_desc, 1> tx{};
    tx[0].buffers = asio::buffer(big);
    asio::error_code ec;
    if (send_view.sendmmsg_some(tx, ec) != 1 || ec)
      return 5;

    std::array<char, 4> storage{};
    std::array<recv_desc, 1> rx{};
    rx[0].buffers = asio::buffer(storage);
    if (recv_view.recvmmsg_some(rx, ec) != 1 || ec)
      return 6;
    if (rx[0].bytes_transferred != 4 ||
        rx[0].flags != asio::mmsg::message_truncated)
      return 7;

    const std::array<char, 2> small{'h', 'i'};
    tx[0].buffers = asio::buffer(small);
    if (send_view.sendmmsg_some(tx, ec) != 1 || ec)
      return 8;
    rx[0].flags = asio::mmsg::message_truncated;
    if (recv_view.recvmmsg_some(rx, ec) != 1 || ec)
      return 9;
    if (rx[0].bytes_transferred != 2 || rx[0].flags != 0)
      return 10;
  }

  // (ec)/(flags,ec) overloads and throwing version.
  {
    const std::array<char, 2> payload{'z', 'z'};
    std::array<send_desc, 1> tx{};
    tx[0].buffers = asio::buffer(payload);
    asio::error_code ec;
    if (send_view.sendmmsg_some(tx, ec) != 1 || ec)
      return 11;

    std::array<char, 8> storage{};
    std::array<recv_desc, 1> rx{};
    rx[0].buffers = asio::buffer(storage);
    auto n = recv_view.recvmmsg_some(rx, 0, ec);
    if (ec || n != 1 || rx[0].bytes_transferred != 2)
      return 12;
    bool threw = false;
    try {
      (void)recv_view.recvmmsg_some(rx, 1);
    } catch (const asio::system_error& e) {
      threw = (e.code() == asio::error::invalid_argument);
    }
    if (!threw)
      return 13;
  }

  return 0;
}

// C03: async_sendmmsg_some (two overloads) and the backend send branch.
int run_c03() {
  connected_pair p;
  udp_mmsg_view send_view(p.a);
  udp_mmsg_view recv_view(p.b);

  std::array<char, 3> p1{'a', 'b', 'c'};
  std::array<char, 3> p2{'d', 'e', 'f'};
  std::array<send_desc, 2> tx{};
  tx[0].buffers = asio::buffer(p1);
  tx[1].buffers = asio::buffer(p2);

  // (flags, token) overload: single completion with 2.
  {
    state st;
    send_view.async_sendmmsg_some(tx, 0, handler{&st});
    if (st.calls != 0)
      return 1;
    p.io.run();
    if (st.calls != 1 || st.ec || st.count != 2)
      return 2;
  }

  p.io.restart();
  std::array<char, 4> r1{};
  std::array<char, 4> r2{};
  std::array<recv_desc, 2> rx{};
  rx[0].buffers = asio::buffer(r1);
  rx[1].buffers = asio::buffer(r2);
  state recv_state;
  recv_view.async_recvmmsg_some(rx, handler{&recv_state});
  p.io.run();
  if (recv_state.calls != 1 || recv_state.ec || recv_state.count != 2)
    return 3;

  // (token) overload.
  {
    p.io.restart();
    std::array<send_desc, 1> one{};
    one[0].buffers = asio::buffer(p1);
    state st;
    send_view.async_sendmmsg_some(one, handler{&st});
    p.io.run();
    if (st.calls != 1 || st.ec || st.count != 1)
      return 4;
  }

  // Non-zero flags error.
  {
    p.io.restart();
    std::array<send_desc, 1> one{};
    one[0].buffers = asio::buffer(p1);
    state st;
    send_view.async_sendmmsg_some(one, 1, handler{&st});
    p.io.run();
    if (st.calls != 1 || st.ec != asio::error::invalid_argument ||
        st.count != 0)
      return 5;
  }

#if defined(ASIO_MMSG_BACKEND_IOCP)
  // Internal submit_slot0<send> path via the service.
  {
    p.io.restart();
    auto& svc = asio::use_service<
        asio::mmsg::detail::win_iocp_mmsg_service<udp>>(p.io);
    auto& impl = asio::mmsg::detail::socket_probe<udp, asio::any_io_executor>::
        object(p.a)
            .get_implementation();
    std::array<char, 3> payload{'s', 'l', '0'};
    std::array<send_desc, 1> one{};
    one[0].buffers = asio::buffer(payload);
    asio::mmsg::detail::small_mmsg_list list;
    if (!list.reset_slots(1) || !list.reset_buffers(1)) {
      std::fprintf(stderr, "C03 [slot0] expected fixture storage reset "
                           "success, got allocation failure\n");
      return 8;
    }
    state st;
    using handler_t = handler;
    using op_t = asio::mmsg::detail::win_iocp_mmsg_op<
        asio::mmsg::detail::kind::send, send_desc, handler_t,
        asio::io_context::executor_type>;
    handler_t h{&st};
    op_t::ptr ptr{asio::detail::addressof(h), op_t::ptr::allocate(h), nullptr};
    ptr.p = new (ptr.v) op_t(
        std::span<send_desc>(one),
        asio::detail::socket_ops::weak_cancel_token_type(impl.cancel_token_),
        impl.state_, h, p.io.get_executor());
    auto* raw = ptr.p;
    ptr.v = ptr.p = nullptr;

    list.layout[0] = {0, 1, 3};
    list.first(0)[0].buf = payload.data();
    list.first(0)[0].len = 3;
    raw->arm_slot0(3);
    asio::cancellation_slot empty_slot;
    auto* target = svc.cancel_target(impl, raw, empty_slot);
    svc.submit_slot0<asio::mmsg::detail::kind::send>(impl, *raw, list, target);
    p.io.run();
    if (st.calls != 1 || st.ec || st.count != 1)
      return 6;
    if (one[0].bytes_transferred != 3)
      return 7;
  }
#endif

  return 0;
}

// C04: async_recvmmsg_some (two overloads), queued and suspended paths, short
// slot truncation.
int run_c04() {
  connected_pair p;
  udp_mmsg_view send_view(p.a);
  udp_mmsg_view recv_view(p.b);

  std::array<char, 9> big{'0', '1', '2', '3', '4',
                          '5', '6', '7', '8'};
  std::array<send_desc, 1> tx{};
  tx[0].buffers = asio::buffer(big);
  asio::error_code ec;
  if (send_view.sendmmsg_some(tx, ec) != 1 || ec)
    return 1;

  // Queued path: short slot gets truncation, not an error.
  {
    std::array<char, 4> storage{};
    std::array<recv_desc, 1> rx{};
    rx[0].buffers = asio::buffer(storage);
    state st;
    recv_view.async_recvmmsg_some(rx, handler{&st});
    p.io.run();
    if (st.calls != 1 || st.ec || st.count != 1)
      return 2;
    if (rx[0].bytes_transferred != 4 ||
        rx[0].flags != asio::mmsg::message_truncated)
      return 3;
  }

  // Suspended path: post the packet after initiation.
  {
    p.io.restart();
    std::array<char, 4> storage{};
    std::array<recv_desc, 1> rx{};
    rx[0].buffers = asio::buffer(storage);
    state st;
    recv_view.async_recvmmsg_some(rx, 0, handler{&st});
    asio::post(p.io, [&] {
      const std::array<char, 6> payload{'1', '2', '3', '4', '5', '6'};
      std::array<send_desc, 1> t{};
      t[0].buffers = asio::buffer(payload);
      asio::error_code e;
      send_view.sendmmsg_some(t, e);
    });
    p.io.run();
    if (st.calls != 1 || st.ec || st.count != 1)
      return 4;
    if (rx[0].bytes_transferred != 4 ||
        rx[0].flags != asio::mmsg::message_truncated)
      return 5;
  }

  return 0;
}

// C05-FA: connected and unconnected empty payloads, then non-empty, sync and
// async both see two datagrams, first byte count 0; empty slot arrays consume
// nothing and leave a natively posted marker packet readable.
int run_c05() {
  auto fail = [](const char* group, int code, const char* what,
                 const std::string& expected, const std::string& actual) {
    std::fprintf(stderr,
                 "C05 [%s] FAIL code=%d field=%s expected=%s actual=%s\n",
                 group, code, what, expected.c_str(), actual.c_str());
    return code;
  };
  auto len_text = [](std::size_t n) { return std::to_string(n); };
  auto ep_text = [](const udp::endpoint& ep) {
    return ep.address().to_string() + ":" + std::to_string(ep.port());
  };
  auto bytes_text = [](const char* p, std::size_t n) {
    static const char* digits = "0123456789abcdef";
    std::string s;
    for (std::size_t i = 0; i < n; ++i) {
      const unsigned char u = static_cast<unsigned char>(p[i]);
      if (i)
        s += ",";
      if (u >= 32 && u < 127) {
        s += static_cast<char>(u);
      } else {
        s += "0x";
        s += digits[(u >> 4) & 0xf];
        s += digits[u & 0xf];
      }
    }
    return s;
  };

  // Connected pair, sync (existing group kept; tx write-back and actual values
  // are recorded inside the scope).
  {
    const char* g = "connected-sync";
    connected_pair p;
    udp_mmsg_view send_view(p.a);
    udp_mmsg_view recv_view(p.b);

    std::array<char, 8> empty_storage{};
    std::array<char, 4> nonempty{'d', 'a', 't', 'a'};
    std::array<send_desc, 2> tx{};
    tx[0].buffers = asio::buffer(empty_storage.data(), 0);
    tx[1].buffers = asio::buffer(nonempty);
    tx[0].bytes_transferred = 701;
    tx[1].bytes_transferred = 702;
    asio::error_code ec;
    const auto sn = send_view.sendmmsg_some(tx, ec);
    const std::string send_ec = mmsg_test::ec_text(ec);
    const std::size_t send_n = sn;
    const std::size_t tx0 = tx[0].bytes_transferred;
    const std::size_t tx1 = tx[1].bytes_transferred;
    if (ec || sn != 2)
      return fail(g, 1, "send (ec,count)", "ok/2",
                  send_ec + "/" + len_text(send_n));
    if (tx0 != 0)
      return fail(g, 71, "tx[0].bytes_transferred", "0", len_text(tx0));
    if (tx1 != 4)
      return fail(g, 72, "tx[1].bytes_transferred", "4", len_text(tx1));

    std::array<std::array<char, 8>, 2> storage{};
    std::array<recv_desc, 2> rx{};
    rx[0].buffers = asio::buffer(storage[0]);
    rx[1].buffers = asio::buffer(storage[1]);
    rx[0].bytes_transferred = 888;
    rx[1].bytes_transferred = 888;
    rx[0].flags = 7;
    rx[1].flags = 7;
    const auto rn = recv_view.recvmmsg_some(rx, ec);
    const std::string recv_ec = mmsg_test::ec_text(ec);
    const std::size_t recv_n = rn;
    const std::size_t rx0 = rx[0].bytes_transferred;
    const std::size_t rx1 = rx[1].bytes_transferred;
    const unsigned fl0 = static_cast<unsigned>(rx[0].flags);
    const unsigned fl1 = static_cast<unsigned>(rx[1].flags);
    const std::size_t payload_len =
        rx1 < storage[1].size() ? rx1 : storage[1].size();
    const std::string payload = bytes_text(storage[1].data(), payload_len);
    if (ec || rn != 2)
      return fail(g, 2, "receive (ec,count)", "ok/2",
                  recv_ec + "/" + len_text(recv_n));
    if (rx0 != 0 || rx1 != 4)
      return fail(g, 3, "bytes_transferred", "0,4",
                  len_text(rx0) + "," + len_text(rx1));
    if (fl0 != 0 || fl1 != 0)
      return fail(g, 4, "receive flags", "0,0",
                  len_text(fl0) + "," + len_text(fl1));
    if (std::string_view(storage[1].data(), 4) != "data")
      return fail(g, 5, "second payload", "data", payload);

    // Native marker packet, then an empty slot array must consume nothing.
    const std::array<char, 3> tag{'t', 'a', 'g'};
    const std::size_t tag_sent = p.a.send(asio::buffer(tag));
    if (tag_sent != tag.size())
      return fail(g, 6, "native tag send", "3", len_text(tag_sent));
    const std::size_t avail = p.b.available();
    if (avail != tag.size())
      return fail(g, 7, "receiver available", "3", len_text(avail));
    std::span<recv_desc> none;
    ec = asio::error::invalid_argument;
    const auto en = recv_view.recvmmsg_some(none, ec);
    const std::string empty_ec = mmsg_test::ec_text(ec);
    const std::size_t empty_n = en;
    if (ec || en != 0)
      return fail(g, 8, "empty batch (ec,count)", "ok/0",
                  empty_ec + "/" + len_text(empty_n));
    p.b.non_blocking(true);
    std::array<char, 8> probe_buf{};
    asio::error_code probe_ec;
    const auto pn = p.b.receive(asio::buffer(probe_buf), 0, probe_ec);
    const std::string first_ec = mmsg_test::ec_text(probe_ec);
    const std::size_t first_n = pn;
    const std::string first_text =
        bytes_text(probe_buf.data(),
                   first_n < probe_buf.size() ? first_n : probe_buf.size());
    if (probe_ec || pn != 3 ||
        std::string_view(probe_buf.data(), 3) != "tag")
      return fail(g, 9, "native tag read", "ok/3/tag",
                  first_ec + "/" + len_text(first_n) + "/" + first_text);
    std::array<char, 8> second_buf{};
    asio::error_code second_ec;
    p.b.receive(asio::buffer(second_buf), 0, second_ec);
    const std::string second_ec_text = mmsg_test::ec_text(second_ec);
    if (second_ec != asio::error::would_block)
      return fail(g, 10, "second native read", "would_block",
                  second_ec_text);
    p.b.non_blocking(false);
    std::fprintf(stderr,
                 "C05 [%s] send=(%s,%zu) tx=[%zu,%zu] recv=(%s,%zu) "
                 "rx=[%zu,%zu] flags=[%u,%u] payload=%s empty=(%s,%zu) "
                 "tag_sent=%zu available=%zu native1=(%s,%zu,%s) "
                 "native2=%s\n",
                 g, send_ec.c_str(), send_n, tx0, tx1, recv_ec.c_str(),
                 recv_n, rx0, rx1, fl0, fl1, payload.c_str(),
                 empty_ec.c_str(), empty_n, tag_sent, avail,
                 first_ec.c_str(), first_n, first_text.c_str(),
                 second_ec_text.c_str());
  }

  // Connected pair, async.
  {
    const char* g = "connected-async";
    connected_pair p;
    udp_mmsg_view send_view(p.a);
    udp_mmsg_view recv_view(p.b);

    std::array<char, 8> empty_storage{};
    std::array<char, 4> nonempty{'d', 'a', 't', 'a'};
    std::array<send_desc, 2> tx{};
    tx[0].buffers = asio::buffer(empty_storage.data(), 0);
    tx[1].buffers = asio::buffer(nonempty);
    tx[0].bytes_transferred = 701;
    tx[1].bytes_transferred = 702;
    state st;
    send_view.async_sendmmsg_some(tx, handler{&st});
    const int send_calls_before = st.calls;
    if (st.calls != 0)
      return fail(g, 11, "send callback before run", "0",
                  len_text(static_cast<std::size_t>(st.calls)));
    p.io.run();
    const int send_calls = st.calls;
    const std::string send_ec = mmsg_test::ec_text(st.ec);
    const std::size_t send_n = st.count;
    const std::size_t tx0 = tx[0].bytes_transferred;
    const std::size_t tx1 = tx[1].bytes_transferred;
    if (st.calls != 1 || st.ec || st.count != 2)
      return fail(g, 12, "send completion", "ok/2",
                  send_ec + "/" + len_text(send_n) + " calls=" +
                      std::to_string(send_calls_before) + "->" +
                      std::to_string(send_calls));
    if (tx0 != 0)
      return fail(g, 73, "tx[0].bytes_transferred", "0", len_text(tx0));
    if (tx1 != 4)
      return fail(g, 74, "tx[1].bytes_transferred", "4", len_text(tx1));

    p.io.restart();
    std::array<std::array<char, 8>, 2> storage{};
    std::array<recv_desc, 2> rx{};
    rx[0].buffers = asio::buffer(storage[0]);
    rx[1].buffers = asio::buffer(storage[1]);
    rx[0].bytes_transferred = 888;
    rx[1].bytes_transferred = 888;
    rx[0].flags = 7;
    rx[1].flags = 7;
    state rst;
    recv_view.async_recvmmsg_some(rx, handler{&rst});
    const int recv_calls_before = rst.calls;
    if (rst.calls != 0)
      return fail(g, 13, "recv callback before run", "0",
                  len_text(static_cast<std::size_t>(rst.calls)));
    p.io.run();
    const int recv_calls = rst.calls;
    const std::string recv_ec = mmsg_test::ec_text(rst.ec);
    const std::size_t recv_n = rst.count;
    const std::size_t rx0 = rx[0].bytes_transferred;
    const std::size_t rx1 = rx[1].bytes_transferred;
    const unsigned fl0 = static_cast<unsigned>(rx[0].flags);
    const unsigned fl1 = static_cast<unsigned>(rx[1].flags);
    const std::size_t payload_len =
        rx1 < storage[1].size() ? rx1 : storage[1].size();
    const std::string payload = bytes_text(storage[1].data(), payload_len);
    if (rst.calls != 1 || rst.ec || rst.count != 2)
      return fail(g, 14, "recv completion", "ok/2",
                  recv_ec + "/" + len_text(recv_n) + " calls=" +
                      std::to_string(recv_calls_before) + "->" +
                      std::to_string(recv_calls));
    if (rx0 != 0 || rx1 != 4)
      return fail(g, 15, "bytes_transferred", "0,4",
                  len_text(rx0) + "," + len_text(rx1));
    if (fl0 != 0 || fl1 != 0)
      return fail(g, 16, "receive flags", "0,0",
                  len_text(fl0) + "," + len_text(fl1));
    if (std::string_view(storage[1].data(), 4) != "data")
      return fail(g, 17, "second payload", "data", payload);

    const std::array<char, 3> tag{'t', 'a', 'g'};
    const std::size_t tag_sent = p.a.send(asio::buffer(tag));
    if (tag_sent != tag.size())
      return fail(g, 18, "native tag send", "3", len_text(tag_sent));
    const std::size_t avail = p.b.available();
    if (avail != tag.size())
      return fail(g, 19, "receiver available", "3", len_text(avail));
    p.io.restart();
    std::span<recv_desc> none;
    state est;
    recv_view.async_recvmmsg_some(none, handler{&est});
    const int empty_calls_before = est.calls;
    if (est.calls != 0)
      return fail(g, 20, "empty callback before run", "0",
                  len_text(static_cast<std::size_t>(est.calls)));
    p.io.run();
    const int empty_calls = est.calls;
    const std::string empty_ec = mmsg_test::ec_text(est.ec);
    const std::size_t empty_n = est.count;
    if (est.calls != 1 || est.ec || est.count != 0)
      return fail(g, 21, "empty batch completion", "ok/0",
                  empty_ec + "/" + len_text(empty_n) + " calls=" +
                      std::to_string(empty_calls_before) + "->" +
                      std::to_string(empty_calls));
    p.b.non_blocking(true);
    std::array<char, 8> probe_buf{};
    asio::error_code probe_ec;
    const auto pn = p.b.receive(asio::buffer(probe_buf), 0, probe_ec);
    const std::string first_ec = mmsg_test::ec_text(probe_ec);
    const std::size_t first_n = pn;
    const std::string first_text =
        bytes_text(probe_buf.data(),
                   first_n < probe_buf.size() ? first_n : probe_buf.size());
    if (probe_ec || pn != 3 ||
        std::string_view(probe_buf.data(), 3) != "tag")
      return fail(g, 22, "native tag read", "ok/3/tag",
                  first_ec + "/" + len_text(first_n) + "/" + first_text);
    std::array<char, 8> second_buf{};
    asio::error_code second_ec;
    p.b.receive(asio::buffer(second_buf), 0, second_ec);
    const std::string second_ec_text = mmsg_test::ec_text(second_ec);
    if (second_ec != asio::error::would_block)
      return fail(g, 23, "second native read", "would_block",
                  second_ec_text);
    p.b.non_blocking(false);
    std::fprintf(stderr,
                 "C05 [%s] send=(%s,%zu) send_calls=%d->%d tx=[%zu,%zu] "
                 "recv=(%s,%zu) recv_calls=%d->%d rx=[%zu,%zu] "
                 "flags=[%u,%u] payload=%s empty=(%s,%zu) empty_calls=%d->%d "
                 "tag_sent=%zu available=%zu native1=(%s,%zu,%s) "
                 "native2=%s\n",
                 g, send_ec.c_str(), send_n, send_calls_before, send_calls,
                 tx0, tx1, recv_ec.c_str(), recv_n, recv_calls_before,
                 recv_calls, rx0, rx1, fl0, fl1, payload.c_str(),
                 empty_ec.c_str(), empty_n, empty_calls_before, empty_calls,
                 tag_sent, avail, first_ec.c_str(), first_n, first_text.c_str(),
                 second_ec_text.c_str());
  }

  // Unconnected pair, sync.
  {
    const char* g = "unconnected-sync";
    asio::io_context io;
    const udp::endpoint loopback(asio::ip::address_v4::loopback(), 0);
    socket_t a(io, loopback);
    socket_t b(io, loopback);
    udp_mmsg_view send_view(a);
    udp_mmsg_view recv_view(b);
    const udp::endpoint a_ep = a.local_endpoint();
    const udp::endpoint b_ep = b.local_endpoint();

    std::array<char, 8> empty_storage{};
    std::array<char, 4> nonempty{'d', 'a', 't', 'a'};
    std::array<asio::mmsg::send_to_message<udp::endpoint>, 2> tx{};
    tx[0].buffers = asio::buffer(empty_storage.data(), 0);
    tx[0].destination = b_ep;
    tx[1].buffers = asio::buffer(nonempty);
    tx[1].destination = b_ep;
    tx[0].bytes_transferred = 701;
    tx[1].bytes_transferred = 702;
    asio::error_code ec;
    const auto sn = send_view.sendmmsg_to_some(tx, ec);
    const std::string send_ec = mmsg_test::ec_text(ec);
    const std::size_t send_n = sn;
    const std::size_t tx0 = tx[0].bytes_transferred;
    const std::size_t tx1 = tx[1].bytes_transferred;
    const udp::endpoint dest0 = tx[0].destination;
    const udp::endpoint dest1 = tx[1].destination;
    if (ec || sn != 2)
      return fail(g, 31, "send (ec,count)", "ok/2",
                  send_ec + "/" + len_text(send_n));
    if (tx0 != 0)
      return fail(g, 75, "tx[0].bytes_transferred", "0", len_text(tx0));
    if (tx1 != 4)
      return fail(g, 76, "tx[1].bytes_transferred", "4", len_text(tx1));
    if (dest0 != b_ep || dest1 != b_ep)
      return fail(g, 77, "tx destinations", ep_text(b_ep),
                  ep_text(dest0) + "," + ep_text(dest1));

    std::array<std::array<char, 8>, 2> storage{};
    std::array<asio::mmsg::recv_from_message<udp::endpoint>, 2> rx{};
    rx[0].buffers = asio::buffer(storage[0]);
    rx[1].buffers = asio::buffer(storage[1]);
    rx[0].bytes_transferred = 888;
    rx[1].bytes_transferred = 888;
    rx[0].flags = 7;
    rx[1].flags = 7;
    const udp::endpoint wrong(asio::ip::address_v4::loopback(), 9);
    rx[0].source = wrong;
    rx[1].source = wrong;
    const auto rn = recv_view.recvmmsg_from_some(rx, ec);
    const std::string recv_ec = mmsg_test::ec_text(ec);
    const std::size_t recv_n = rn;
    const std::size_t rx0 = rx[0].bytes_transferred;
    const std::size_t rx1 = rx[1].bytes_transferred;
    const unsigned fl0 = static_cast<unsigned>(rx[0].flags);
    const unsigned fl1 = static_cast<unsigned>(rx[1].flags);
    const udp::endpoint src0 = rx[0].source;
    const udp::endpoint src1 = rx[1].source;
    const std::size_t payload_len =
        rx1 < storage[1].size() ? rx1 : storage[1].size();
    const std::string payload = bytes_text(storage[1].data(), payload_len);
    if (ec || rn != 2)
      return fail(g, 32, "receive (ec,count)", "ok/2",
                  recv_ec + "/" + len_text(recv_n));
    if (rx0 != 0 || rx1 != 4)
      return fail(g, 33, "bytes_transferred", "0,4",
                  len_text(rx0) + "," + len_text(rx1));
    if (fl0 != 0 || fl1 != 0)
      return fail(g, 34, "receive flags", "0,0",
                  len_text(fl0) + "," + len_text(fl1));
    if (src0 != a_ep || src1 != a_ep)
      return fail(g, 35, "sources", ep_text(a_ep),
                  ep_text(src0) + "," + ep_text(src1));
    if (std::string_view(storage[1].data(), 4) != "data")
      return fail(g, 36, "second payload", "data", payload);

    const std::array<char, 3> tag{'t', 'a', 'g'};
    const std::size_t tag_sent = a.send_to(asio::buffer(tag), b_ep);
    if (tag_sent != tag.size())
      return fail(g, 37, "native tag send", "3", len_text(tag_sent));
    const std::size_t avail = b.available();
    if (avail != tag.size())
      return fail(g, 38, "receiver available", "3", len_text(avail));
    std::span<asio::mmsg::recv_from_message<udp::endpoint>> none;
    ec = asio::error::invalid_argument;
    const auto en = recv_view.recvmmsg_from_some(none, ec);
    const std::string empty_ec = mmsg_test::ec_text(ec);
    const std::size_t empty_n = en;
    if (ec || en != 0)
      return fail(g, 39, "empty batch (ec,count)", "ok/0",
                  empty_ec + "/" + len_text(empty_n));
    b.non_blocking(true);
    std::array<char, 8> probe_buf{};
    udp::endpoint from;
    asio::error_code probe_ec;
    const auto pn =
        b.receive_from(asio::buffer(probe_buf), from, 0, probe_ec);
    const std::string first_ec = mmsg_test::ec_text(probe_ec);
    const std::size_t first_n = pn;
    const udp::endpoint first_from = from;
    const std::string first_text =
        bytes_text(probe_buf.data(),
                   first_n < probe_buf.size() ? first_n : probe_buf.size());
    if (probe_ec || pn != 3 ||
        std::string_view(probe_buf.data(), 3) != "tag" || from != a_ep)
      return fail(g, 40, "native tag read", "ok/3/tag/" + ep_text(a_ep),
                  first_ec + "/" + len_text(first_n) + "/" +
                      first_text + "/" + ep_text(first_from));
    std::array<char, 8> second_buf{};
    udp::endpoint second_from;
    asio::error_code second_ec;
    b.receive_from(asio::buffer(second_buf), second_from, 0, second_ec);
    const std::string second_ec_text = mmsg_test::ec_text(second_ec);
    if (second_ec != asio::error::would_block)
      return fail(g, 41, "second native read", "would_block",
                  second_ec_text);
    b.non_blocking(false);
    std::fprintf(stderr,
                 "C05 [%s] send=(%s,%zu) tx=[%zu,%zu] dest=[%s,%s] "
                 "recv=(%s,%zu) rx=[%zu,%zu] flags=[%u,%u] "
                 "src=[%s,%s] expected_src=%s payload=%s empty=(%s,%zu) "
                 "tag_sent=%zu available=%zu native1=(%s,%zu,%s,%s) "
                 "native2=%s\n",
                 g, send_ec.c_str(), send_n, tx0, tx1, ep_text(dest0).c_str(),
                 ep_text(dest1).c_str(), recv_ec.c_str(), recv_n, rx0, rx1,
                 fl0, fl1, ep_text(src0).c_str(), ep_text(src1).c_str(),
                 ep_text(a_ep).c_str(), payload.c_str(), empty_ec.c_str(),
                 empty_n, tag_sent, avail, first_ec.c_str(), first_n,
                 first_text.c_str(), ep_text(first_from).c_str(),
                 second_ec_text.c_str());
  }

  // Unconnected pair, async (existing group kept, sentinels made explicit).
  {
    const char* g = "unconnected-async";
    asio::io_context io;
    const udp::endpoint loopback(asio::ip::address_v4::loopback(), 0);
    socket_t a(io, loopback);
    socket_t b(io, loopback);
    udp_mmsg_view send_view(a);
    udp_mmsg_view recv_view(b);
    const udp::endpoint a_ep = a.local_endpoint();
    const udp::endpoint b_ep = b.local_endpoint();

    std::array<char, 8> empty_storage{};
    std::array<char, 4> nonempty{'d', 'a', 't', 'a'};
    std::array<asio::mmsg::send_to_message<udp::endpoint>, 2> tx{};
    tx[0].buffers = asio::buffer(empty_storage.data(), 0);
    tx[0].destination = b_ep;
    tx[1].buffers = asio::buffer(nonempty);
    tx[1].destination = b_ep;
    tx[0].bytes_transferred = 701;
    tx[1].bytes_transferred = 702;
    state st;
    send_view.async_sendmmsg_to_some(tx, handler{&st});
    const int send_calls_before = st.calls;
    if (st.calls != 0)
      return fail(g, 51, "send callback before run", "0",
                  len_text(static_cast<std::size_t>(st.calls)));
    io.run();
    const int send_calls = st.calls;
    const std::string send_ec = mmsg_test::ec_text(st.ec);
    const std::size_t send_n = st.count;
    const std::size_t tx0 = tx[0].bytes_transferred;
    const std::size_t tx1 = tx[1].bytes_transferred;
    if (st.calls != 1 || st.ec || st.count != 2)
      return fail(g, 52, "send completion", "ok/2",
                  send_ec + "/" + len_text(send_n) + " calls=" +
                      std::to_string(send_calls_before) + "->" +
                      std::to_string(send_calls));
    if (tx0 != 0)
      return fail(g, 78, "tx[0].bytes_transferred", "0", len_text(tx0));
    if (tx1 != 4)
      return fail(g, 79, "tx[1].bytes_transferred", "4", len_text(tx1));

    io.restart();
    std::array<std::array<char, 8>, 2> storage{};
    std::array<asio::mmsg::recv_from_message<udp::endpoint>, 2> rx{};
    rx[0].buffers = asio::buffer(storage[0]);
    rx[1].buffers = asio::buffer(storage[1]);
    rx[0].bytes_transferred = 888;
    rx[1].bytes_transferred = 888;
    rx[0].flags = 7;
    rx[1].flags = 7;
    const udp::endpoint wrong(asio::ip::address_v4::loopback(), 9);
    rx[0].source = wrong;
    rx[1].source = wrong;
    state rst;
    recv_view.async_recvmmsg_from_some(rx, handler{&rst});
    const int recv_calls_before = rst.calls;
    if (rst.calls != 0)
      return fail(g, 53, "recv callback before run", "0",
                  len_text(static_cast<std::size_t>(rst.calls)));
    io.run();
    const int recv_calls = rst.calls;
    const std::string recv_ec = mmsg_test::ec_text(rst.ec);
    const std::size_t recv_n = rst.count;
    const std::size_t rx0 = rx[0].bytes_transferred;
    const std::size_t rx1 = rx[1].bytes_transferred;
    const unsigned fl0 = static_cast<unsigned>(rx[0].flags);
    const unsigned fl1 = static_cast<unsigned>(rx[1].flags);
    const udp::endpoint src0 = rx[0].source;
    const udp::endpoint src1 = rx[1].source;
    const std::size_t payload_len =
        rx1 < storage[1].size() ? rx1 : storage[1].size();
    const std::string payload = bytes_text(storage[1].data(), payload_len);
    if (rst.calls != 1 || rst.ec || rst.count != 2)
      return fail(g, 54, "recv completion", "ok/2",
                  recv_ec + "/" + len_text(recv_n) + " calls=" +
                      std::to_string(recv_calls_before) + "->" +
                      std::to_string(recv_calls));
    if (rx0 != 0 || rx1 != 4)
      return fail(g, 55, "bytes_transferred", "0,4",
                  len_text(rx0) + "," + len_text(rx1));
    if (fl0 != 0 || fl1 != 0)
      return fail(g, 56, "receive flags", "0,0",
                  len_text(fl0) + "," + len_text(fl1));
    if (src0 != a_ep || src1 != a_ep)
      return fail(g, 57, "sources", ep_text(a_ep),
                  ep_text(src0) + "," + ep_text(src1));
    if (std::string_view(storage[1].data(), 4) != "data")
      return fail(g, 58, "second payload", "data", payload);

    const std::array<char, 3> tag{'t', 'a', 'g'};
    const std::size_t tag_sent = a.send_to(asio::buffer(tag), b_ep);
    if (tag_sent != tag.size())
      return fail(g, 59, "native tag send", "3", len_text(tag_sent));
    const std::size_t avail = b.available();
    if (avail != tag.size())
      return fail(g, 60, "receiver available", "3", len_text(avail));
    io.restart();
    std::span<asio::mmsg::recv_from_message<udp::endpoint>> none;
    state est;
    recv_view.async_recvmmsg_from_some(none, handler{&est});
    const int empty_calls_before = est.calls;
    if (est.calls != 0)
      return fail(g, 61, "empty callback before run", "0",
                  len_text(static_cast<std::size_t>(est.calls)));
    io.run();
    const int empty_calls = est.calls;
    const std::string empty_ec = mmsg_test::ec_text(est.ec);
    const std::size_t empty_n = est.count;
    if (est.calls != 1 || est.ec || est.count != 0)
      return fail(g, 62, "empty batch completion", "ok/0",
                  empty_ec + "/" + len_text(empty_n) + " calls=" +
                      std::to_string(empty_calls_before) + "->" +
                      std::to_string(empty_calls));
    b.non_blocking(true);
    std::array<char, 8> probe_buf{};
    udp::endpoint from;
    asio::error_code probe_ec;
    const auto pn =
        b.receive_from(asio::buffer(probe_buf), from, 0, probe_ec);
    const std::string first_ec = mmsg_test::ec_text(probe_ec);
    const std::size_t first_n = pn;
    const udp::endpoint first_from = from;
    const std::string first_text =
        bytes_text(probe_buf.data(),
                   first_n < probe_buf.size() ? first_n : probe_buf.size());
    if (probe_ec || pn != 3 ||
        std::string_view(probe_buf.data(), 3) != "tag" || from != a_ep)
      return fail(g, 63, "native tag read", "ok/3/tag/" + ep_text(a_ep),
                  first_ec + "/" + len_text(first_n) + "/" +
                      first_text + "/" + ep_text(first_from));
    std::array<char, 8> second_buf{};
    udp::endpoint second_from;
    asio::error_code second_ec;
    b.receive_from(asio::buffer(second_buf), second_from, 0, second_ec);
    const std::string second_ec_text = mmsg_test::ec_text(second_ec);
    if (second_ec != asio::error::would_block)
      return fail(g, 64, "second native read", "would_block",
                  second_ec_text);
    b.non_blocking(false);
    std::fprintf(stderr,
                 "C05 [%s] send=(%s,%zu) send_calls=%d->%d tx=[%zu,%zu] "
                 "recv=(%s,%zu) recv_calls=%d->%d rx=[%zu,%zu] "
                 "flags=[%u,%u] src=[%s,%s] expected_src=%s payload=%s "
                 "empty=(%s,%zu) empty_calls=%d->%d tag_sent=%zu "
                 "available=%zu native1=(%s,%zu,%s,%s) native2=%s\n",
                 g, send_ec.c_str(), send_n, send_calls_before, send_calls,
                 tx0, tx1, recv_ec.c_str(), recv_n, recv_calls_before,
                 recv_calls, rx0, rx1, fl0, fl1, ep_text(src0).c_str(),
                 ep_text(src1).c_str(), ep_text(a_ep).c_str(),
                 payload.c_str(), empty_ec.c_str(), empty_n,
                 empty_calls_before, empty_calls, tag_sent, avail,
                 first_ec.c_str(), first_n, first_text.c_str(),
                 ep_text(first_from).c_str(), second_ec_text.c_str());
  }

  return 0;
}

// C06: empty buffer sequences, one zero-length buffer, multiple empty segments
// all send one zero-byte datagram. A non-empty packet into a zero-capacity
// slot succeeds and reports truncation.
int run_c06() {
  connected_pair p;
  udp_mmsg_view send_view(p.a);
  udp_mmsg_view recv_view(p.b);

  // Empty sequence normalized to one zero-length segment.
  {
    std::array<send_vec, 1> tx{};
    tx[0].buffers = {};
    asio::error_code ec;
    if (send_view.sendmmsg_some(tx, ec) != 1 || ec)
      return 1;

    std::array<char, 8> storage{};
    std::array<recv_desc, 1> rx{};
    rx[0].buffers = asio::buffer(storage);
    if (recv_view.recvmmsg_some(rx, ec) != 1 || ec)
      return 2;
    if (rx[0].bytes_transferred != 0)
      return 3;
  }

  // Single zero-length buffer.
  {
    std::array<char, 8> storage{};
    std::array<send_desc, 1> tx{};
    tx[0].buffers = asio::buffer(storage.data(), 0);
    asio::error_code ec;
    if (send_view.sendmmsg_some(tx, ec) != 1 || ec)
      return 4;

    std::array<recv_desc, 1> rx{};
    rx[0].buffers = asio::buffer(storage);
    if (recv_view.recvmmsg_some(rx, ec) != 1 || ec)
      return 5;
    if (rx[0].bytes_transferred != 0)
      return 6;
  }

  // Multiple empty segments.
  {
    std::array<char, 8> storage{};
    std::array<send_vec, 1> tx{};
    tx[0].buffers = {asio::buffer(storage.data(), 0),
                     asio::buffer(storage.data(), 0)};
    asio::error_code ec;
    if (send_view.sendmmsg_some(tx, ec) != 1 || ec)
      return 7;

    std::array<recv_desc, 1> rx{};
    rx[0].buffers = asio::buffer(storage);
    if (recv_view.recvmmsg_some(rx, ec) != 1 || ec)
      return 8;
    if (rx[0].bytes_transferred != 0)
      return 9;
  }

  // Non-empty packet into a zero-capacity slot: one datagram, length 0,
  // truncation flag.
  {
    const std::array<char, 4> payload{'d', 'a', 't', 'a'};
    std::array<send_desc, 1> tx{};
    tx[0].buffers = asio::buffer(payload);
    asio::error_code ec;
    if (send_view.sendmmsg_some(tx, ec) != 1 || ec)
      return 10;

    std::array<char, 8> storage{};
    std::array<recv_desc, 1> rx{};
    rx[0].buffers = asio::buffer(storage.data(), 0);
    rx[0].flags = 55;
    if (recv_view.recvmmsg_some(rx, ec) != 1 || ec)
      return 11;
    if (rx[0].bytes_transferred != 0 ||
        rx[0].flags != asio::mmsg::message_truncated)
      return 12;
  }

  return 0;
}

// FI02-R3B: converts a recorded bad-slot index (or the no-error sentinel
// size_t(-1)) into an explicit ptrdiff_t for %td output. 0, 31 and the
// sentinel are preserved; the sample check below exercises the helper only.
inline std::ptrdiff_t c07_bad_index(std::size_t bad) noexcept {
  if (bad == static_cast<std::size_t>(-1))
    return static_cast<std::ptrdiff_t>(-1);
  return static_cast<std::ptrdiff_t>(bad);
}

// C07: 32x3 segments, each carrying its own sequence/segment/tail byte.
// 32x2 and 33x1 controls.
int run_c07() {
  // FI02-R3B self-check: local index samples preserve 0, 31 and the no-error
  // sentinel (-1) through the same helper used by the real diagnostics.
  {
    const std::ptrdiff_t s0 = c07_bad_index(0);
    const std::ptrdiff_t s31 = c07_bad_index(31);
    const std::ptrdiff_t snone = c07_bad_index(static_cast<std::size_t>(-1));
    std::fprintf(stderr,
                 "C07 [selfcheck] index samples: 0->%td 31->%td none->%td "
                 "expected=(0,31,-1)\n",
                 s0, s31, snone);
    if (s0 != 0 || s31 != 31 || snone != -1)
      return 40;
  }

  connected_pair p;
  udp_mmsg_view send_view(p.a);
  udp_mmsg_view recv_view(p.b);

  // 32 descriptors x 3 segments = 96 segments, each 2 bytes.
  {
    constexpr std::size_t count = 32;
    constexpr std::size_t segs = 3;
    std::array<std::array<char, segs * 2>, count> payloads{};
    std::array<send_vec, count> tx{};
    for (std::size_t i = 0; i < count; ++i) {
      for (std::size_t j = 0; j < segs; ++j) {
        payloads[i][j * 2] = static_cast<char>(i);
        payloads[i][j * 2 + 1] = static_cast<char>(j);
      }
      tx[i].buffers = {
          asio::buffer(payloads[i].data() + 0, 2),
          asio::buffer(payloads[i].data() + 2, 2),
          asio::buffer(payloads[i].data() + 4, 2)};
    }
    asio::error_code ec;
    auto sent = send_view.sendmmsg_some(tx, ec);
    std::size_t tx_checked = 0;
    std::size_t tx_bad = static_cast<std::size_t>(-1);
    for (std::size_t i = 0; i < count; ++i) {
      ++tx_checked;
      if (tx[i].bytes_transferred != segs * 2 &&
          tx_bad == static_cast<std::size_t>(-1))
        tx_bad = i;
    }
    if (ec || sent != count) {
      std::fprintf(stderr,
                   "C07 [32x3] send rejected: expected sent=%zu ec=ok; got "
                   "sent=%zu ec=%s\n",
                   count, static_cast<std::size_t>(sent),
                   mmsg_test::ec_text(ec).c_str());
      return 1;
    }
    if (tx_bad != static_cast<std::size_t>(-1)) {
      std::fprintf(stderr,
                   "C07 [32x3] send length mismatch at slot %zu: got=%zu "
                   "expected=%zu\n",
                   tx_bad, tx[tx_bad].bytes_transferred, segs * 2);
      return 2;
    }

    std::array<std::array<char, segs * 2>, count> storage{};
    std::array<recv_vec, count> rx{};
    for (std::size_t i = 0; i < count; ++i) {
      rx[i].buffers = {asio::buffer(storage[i].data() + 0, 2),
                       asio::buffer(storage[i].data() + 2, 2),
                       asio::buffer(storage[i].data() + 4, 2)};
    }
    auto received = recv_view.recvmmsg_some(rx, ec);
    if (ec || received != count) {
      std::fprintf(stderr,
                   "C07 [32x3] recv rejected: expected received=%zu ec=ok; "
                   "got received=%zu ec=%s\n",
                   count, static_cast<std::size_t>(received),
                   mmsg_test::ec_text(ec).c_str());
      return 3;
    }
    std::size_t rx_checked = 0;
    std::size_t rx_bad = static_cast<std::size_t>(-1);
    for (std::size_t i = 0; i < count; ++i) {
      ++rx_checked;
      if ((rx[i].bytes_transferred != segs * 2 || rx[i].flags != 0 ||
           storage[i] != payloads[i]) &&
          rx_bad == static_cast<std::size_t>(-1))
        rx_bad = i;
    }
    const std::ptrdiff_t tx_bad_out = c07_bad_index(tx_bad);
    const std::ptrdiff_t rx_bad_out = c07_bad_index(rx_bad);
    std::fprintf(stderr,
                 "C07 [32x3] sent=%zu tx_checked=%zu tx_bad=%td "
                 "received=%zu rx_checked=%zu rx_bad=%td segments_per_slot=3 "
                 "bytes_per_slot=%zu\n",
                 static_cast<std::size_t>(sent), tx_checked, tx_bad_out,
                 static_cast<std::size_t>(received), rx_checked, rx_bad_out,
                 segs * 2);
    if (rx_bad != static_cast<std::size_t>(-1)) {
      std::fprintf(stderr,
                   "C07 [32x3] recv slot %zu mismatch: bytes=%zu expected=%zu "
                   "flags=%d\n",
                   rx_bad, rx[rx_bad].bytes_transferred, segs * 2,
                   static_cast<int>(rx[rx_bad].flags));
      return 4;
    }
  }

  // 32x2 control.
  {
    constexpr std::size_t count = 32;
    std::array<std::array<char, 4>, count> payloads{};
    std::array<send_vec, count> tx{};
    for (std::size_t i = 0; i < count; ++i) {
      payloads[i] = {static_cast<char>(i), 1, 2, 3};
      tx[i].buffers = {asio::buffer(payloads[i].data(), 2),
                       asio::buffer(payloads[i].data() + 2, 2)};
    }
    asio::error_code ec;
    if (send_view.sendmmsg_some(tx, ec) != count || ec)
      return 6;
    std::array<std::array<char, 4>, count> storage{};
    std::array<recv_vec, count> rx{};
    for (std::size_t i = 0; i < count; ++i) {
      rx[i].buffers = {asio::buffer(storage[i].data(), 2),
                       asio::buffer(storage[i].data() + 2, 2)};
    }
    if (recv_view.recvmmsg_some(rx, ec) != count || ec)
      return 7;
    for (std::size_t i = 0; i < count; ++i) {
      if (storage[i] != payloads[i] || rx[i].bytes_transferred != 4)
        return 8;
    }
  }

  // 33x1 control.
  {
    constexpr std::size_t count = 33;
    std::array<char, count> payloads{};
    std::array<send_desc, count> tx{};
    for (std::size_t i = 0; i < count; ++i) {
      payloads[i] = static_cast<char>(i);
      tx[i].buffers = asio::buffer(&payloads[i], 1);
    }
    asio::error_code ec;
    if (send_view.sendmmsg_some(tx, ec) != count || ec)
      return 9;
    std::array<char, count> storage{};
    std::array<recv_desc, count> rx{};
    for (std::size_t i = 0; i < count; ++i)
      rx[i].buffers = asio::buffer(&storage[i], 1);
    if (recv_view.recvmmsg_some(rx, ec) != count || ec)
      return 10;
    if (storage != payloads)
      return 11;
  }

  // Proxy buffers: real loopback send/receive with implicit-conversion-only
  // elements (2+3 = 5 bytes).
  {
    using psend = asio::mmsg::send_message<std::array<const_proxy, 2>>;
    using precv = asio::mmsg::recv_message<std::array<mutable_proxy, 2>>;

    std::array<char, 8> payload{};
    for (std::size_t i = 0; i < payload.size(); ++i)
      payload[i] = static_cast<char>('A' + i);
    std::array<psend, 1> tx{};
    tx[0].buffers = {const_proxy{asio::const_buffer(payload.data() + 0, 2)},
                     const_proxy{asio::const_buffer(payload.data() + 2, 3)}};
    asio::error_code ec;
    const auto psent = send_view.sendmmsg_some(tx, ec);
    if (psent != 1 || ec) {
      std::fprintf(stderr,
                   "C07 [proxy] send rejected: expected sent=1 ec=ok; got "
                   "sent=%zu ec=%s\n",
                   static_cast<std::size_t>(psent),
                   mmsg_test::ec_text(ec).c_str());
      return 12;
    }
    if (tx[0].bytes_transferred != 5) {
      std::fprintf(stderr,
                   "C07 [proxy] send length mismatch: got=%zu expected=5\n",
                   tx[0].bytes_transferred);
      return 13;
    }

    std::array<char, 8> storage{};
    std::array<precv, 1> rx{};
    rx[0].buffers = {mutable_proxy{asio::mutable_buffer(storage.data() + 0, 2)},
                     mutable_proxy{asio::mutable_buffer(storage.data() + 2, 3)}};
    const auto precv_n = recv_view.recvmmsg_some(rx, ec);
    if (precv_n != 1 || ec) {
      std::fprintf(stderr,
                   "C07 [proxy] recv rejected: expected received=1 ec=ok; got "
                   "received=%zu ec=%s\n",
                   static_cast<std::size_t>(precv_n),
                   mmsg_test::ec_text(ec).c_str());
      return 14;
    }
    if (rx[0].bytes_transferred != 5) {
      std::fprintf(stderr,
                   "C07 [proxy] recv length mismatch: got=%zu expected=5\n",
                   rx[0].bytes_transferred);
      return 15;
    }
    if (std::string_view(storage.data(), 5) != std::string_view(payload.data(), 5)) {
      std::fprintf(stderr,
                   "C07 [proxy] content mismatch: got=%.5s expected=%.5s\n",
                   storage.data(), payload.data());
      return 16;
    }
    std::fprintf(stderr,
                 "C07 [proxy] sent=%zu send_bytes=%zu received=%zu recv_bytes=%zu "
                 "content=%.5s ec=%s\n",
                 static_cast<std::size_t>(psent), tx[0].bytes_transferred,
                 static_cast<std::size_t>(precv_n), rx[0].bytes_transferred,
                 storage.data(), mmsg_test::ec_text(ec).c_str());
  }

  // Compile-time negative: a read-only proxy sequence is rejected for receive.
  {
    using bad_recv = asio::mmsg::recv_message<std::array<const_proxy, 2>>;
    static_assert(!asio::mmsg::detail::message_range<
                  asio::mmsg::detail::kind::recv, udp,
                  std::array<bad_recv, 1>&>);
    (void)sizeof(bad_recv);
  }

  return 0;
}

// C08: observe small_mmsg_list layout/buffers/headers and results.slots
// uses_heap across 32x2, 32x3, 33x1.
int run_c08() {
  using namespace asio::mmsg::detail;

  // 32 x 2: everything inline.
  {
    std::array<char, 4> payload{};
    std::vector<asio::const_buffer> bufs{asio::buffer(payload.data(), 2),
                                         asio::buffer(payload.data() + 2, 2)};
    std::array<send_vec, 32> msgs{};
    for (auto& m : msgs)
      m.buffers = bufs;
    small_mmsg_list list;
    batch_result<kind::send> out;
    auto step = prepare_batch<kind::send>(std::span<send_vec>(msgs), list, out);
    if (step.ec || step.limit != 32)
      return 1;
    if (list.layout.uses_heap() || list.buffers.uses_heap() ||
        out.uses_heap())
      return 2;
#if defined(ASIO_MMSG_BACKEND_REACTIVE)
    if (list.headers.uses_heap())
      return 3;
#endif
  }

  // 32 x 3: only the segment array spills.
  {
    std::array<char, 6> payload{};
    std::vector<asio::const_buffer> bufs{asio::buffer(payload.data(), 2),
                                         asio::buffer(payload.data() + 2, 2),
                                         asio::buffer(payload.data() + 4, 2)};
    std::array<send_vec, 32> msgs{};
    for (auto& m : msgs)
      m.buffers = bufs;
    small_mmsg_list list;
    batch_result<kind::send> out;
    auto step = prepare_batch<kind::send>(std::span<send_vec>(msgs), list, out);
    if (step.ec || step.limit != 32)
      return 4;
    if (list.layout.uses_heap() || !list.buffers.uses_heap() ||
        out.uses_heap())
      return 5;
#if defined(ASIO_MMSG_BACKEND_REACTIVE)
    if (list.headers.uses_heap())
      return 6;
#endif
  }

  // 33 x 1: layout and results spill, buffers stay inline.
  {
    std::array<char, 1> payload{};
    std::array<send_desc, 33> msgs{};
    for (auto& m : msgs)
      m.buffers = asio::buffer(payload.data(), 1);
    small_mmsg_list list;
    batch_result<kind::send> out;
    auto step = prepare_batch<kind::send>(std::span<send_desc>(msgs), list, out);
    if (step.ec || step.limit != 33)
      return 7;
    if (!list.layout.uses_heap() || list.buffers.uses_heap() ||
        !out.uses_heap())
      return 8;
#if defined(ASIO_MMSG_BACKEND_REACTIVE)
    if (!list.headers.uses_heap())
      return 9;
#endif
  }

  return 0;
}

} // namespace

int main(int argc, char** argv) {
  if (argc != 2)
    return 2;
  const std::string_view id(argv[1]);
  if (id == "C01")
    return run_c01();
  if (id == "C02")
    return run_c02();
  if (id == "C03")
    return run_c03();
  if (id == "C04")
    return run_c04();
  if (id == "C05")
    return run_c05();
  if (id == "C06")
    return run_c06();
  if (id == "C07")
    return run_c07();
  if (id == "C08")
    return run_c08();
  return 1;
}
