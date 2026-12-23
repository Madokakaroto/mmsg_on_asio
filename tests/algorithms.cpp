#include <mmsg/mmsg.hpp>
#include "support.hpp"

#include <asio/any_io_executor.hpp>
#include <asio/bind_allocator.hpp>
#include <asio/associated_executor.hpp>
#include <asio/associator.hpp>
#include <asio/bind_cancellation_slot.hpp>
#include <asio/bind_executor.hpp>
#include <asio/bind_immediate_executor.hpp>
#include <asio/buffer.hpp>
#include <asio/io_context.hpp>
#include <asio/ip/udp.hpp>
#include <asio/strand.hpp>
#include <array>
#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <memory>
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
using send_desc = asio::mmsg::send_to_message<udp::endpoint>;
using recv_desc = asio::mmsg::recv_from_message<udp::endpoint>;
using conn_send = asio::mmsg::send_message<>;
using conn_recv = asio::mmsg::recv_message<>;
using namespace asio::mmsg::detail;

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

struct alloc_stats {
  static inline int allocs = 0;
  static inline int frees = 0;
};

template <class T>
struct counting_allocator {
  using value_type = T;
  counting_allocator() = default;
  template <class U>
  counting_allocator(const counting_allocator<U>&) noexcept {}
  T* allocate(std::size_t n) {
    ++alloc_stats::allocs;
    return static_cast<T*>(std::malloc(n * sizeof(T)));
  }
  void deallocate(T* p, std::size_t) noexcept {
    ++alloc_stats::frees;
    std::free(p);
  }
  template <class U>
  bool operator==(const counting_allocator<U>&) const noexcept { return true; }
  template <class U>
  bool operator!=(const counting_allocator<U>&) const noexcept { return false; }
};

// FL02: continuation probe records how many times the user's continuation
// hook is queried, the condition total at query time, and the configured
// return value.
struct continuation_record {
  int queries = 0;
  std::vector<std::size_t> totals_at_query;
};

struct continuation_probe {
  using allocator_type = counting_allocator<char>;
  continuation_record* rec = nullptr;
  std::size_t* last_total = nullptr;
  bool configured = false;
  state* st = nullptr;

  void operator()(asio::error_code ec, std::size_t n) const {
    if (st) {
      ++st->calls;
      st->ec = ec;
      st->count = n;
    }
  }
  allocator_type get_allocator() const noexcept { return {}; }
};

inline bool asio_handler_is_continuation(continuation_probe* p) {
  ++p->rec->queries;
  if (p->last_total)
    p->rec->totals_at_query.push_back(*p->last_total);
  return p->configured;
}

// G01: step_size.
int run_g01() {
  if (step_size(65536, 12) != 12)
    return 1;
  if (step_size(65536, 1500) != 1024)
    return 2;
  if (step_size(1, 12) != 1)
    return 3;
  if (step_size(0, 12) != 0)
    return 4;
  if (step_size(65536, 0) != 0)
    return 5;
  if (step_size(1500, 1500) != 1024)
    return 6;
  return 0;
}

// G02 (G02-R2): batch_cursor splits 1500 fully consumed into 1024+476; partial
// first round (consume 3) starts the next round at data()+3. Only the
// existing next/consume calls are used; the offsets and totals are printed
// from the real cursor state.
int run_g02() {
  std::array<int, 1500> data{};
  batch_cursor<int> cursor{std::span<int>(data)};
  auto p1 = cursor.next(65536);
  const std::size_t p1_size = p1.size();
  const std::ptrdiff_t p1_off = p1.data() - data.data();
  cursor.consume(p1.size());
  const std::size_t total_after_p1 = cursor.total();
  auto p2 = cursor.next(65536);
  const std::size_t p2_size = p2.size();
  const std::ptrdiff_t p2_off = p2.data() - data.data();
  cursor.consume(p2.size());
  const std::size_t total_after_p2 = cursor.total();
  const std::size_t remaining_after_p2 = cursor.remaining().size();
  std::fprintf(stderr,
               "G02 [full] p1=(size=%zu offset=%td) total_after_p1=%zu "
               "p2=(size=%zu offset=%td) total_after_p2=%zu remaining=%zu "
               "expected=(1024,0,1024,476,1024,1500,0)\n",
               p1_size, p1_off, total_after_p1, p2_size, p2_off,
               total_after_p2, remaining_after_p2);
  if (p1_size != 1024)
    return 1;
  if (p2_size != 476)
    return 2;
  if (total_after_p2 != 1500 || remaining_after_p2 != 0)
    return 3;
  if (p2_off != 1024)
    return 7; // second offered slice must start right after the first

  // Partial first round: consume only 3, next round starts at data()+3.
  batch_cursor<int> c2{std::span<int>(data)};
  auto q1 = c2.next(65536);
  const std::size_t q1_size = q1.size();
  c2.consume(3);
  const std::size_t total_after_q1 = c2.total();
  auto q2 = c2.next(65536);
  const std::size_t q2_size = q2.size();
  // Verify q2 lies inside the same array before computing the offset.
  const bool same_array = (q2.data() >= data.data()) &&
                          (q2.data() <= data.data() + data.size());
  const std::ptrdiff_t q2_off =
      same_array ? static_cast<std::ptrdiff_t>(q2.data() - data.data()) : -1;
  std::fprintf(stderr,
               "G02 [partial] q1_size=%zu total_after_q1=%zu q2=(size=%zu "
               "offset=%td) same_array=%d expected=(1024,3,1024,3,1)\n",
               q1_size, total_after_q1, q2_size, q2_off, same_array ? 1 : 0);
  if (q1_size != 1024) {
    std::fprintf(stderr, "G02 [partial] first offered size=%zu expected=1024\n",
                 q1_size);
    return 8;
  }
  if (total_after_q1 != 3) {
    std::fprintf(stderr,
                 "G02 [partial] total after consume(3)=%zu expected=3\n",
                 total_after_q1);
    return 4;
  }
  if (q2.data() != data.data() + 3) {
    std::fprintf(stderr,
                 "G02 [partial] q2 pointer=%p expected=%p (offset=%td "
                 "expected=3)\n",
                 static_cast<const void*>(q2.data()),
                 static_cast<const void*>(data.data() + 3), q2_off);
    return 5;
  }
  if (q2_off != 3) {
    std::fprintf(stderr, "G02 [partial] q2 offset=%td expected=3\n", q2_off);
    return 9;
  }
  if (q2_size != 1024) {
    std::fprintf(stderr, "G02 [partial] q2 size=%zu expected=1024\n", q2_size);
    return 6;
  }
  return 0;
}

// G03: round_guard/view_access is open initially, invalid after close; Windows
// reopen keeps the old token expired, a new snapshot is valid.
int run_g03() {
  asio::io_context io;
  const udp::endpoint loopback(asio::ip::address_v4::loopback(), 0);
  socket_t s(io, loopback);
  udp_mmsg_view v(s);

  auto g = view_access::snapshot(v);
  if (!view_access::can_continue(v, g))
    return 1;

  s.close();
  if (view_access::can_continue(v, g))
    return 2;

  s.open(udp::v4());
  s.bind(loopback);
#if defined(ASIO_MMSG_BACKEND_IOCP)
  // Old token is still expired; a new snapshot is valid.
  if (view_access::can_continue(v, g))
    return 3;
  auto g2 = view_access::snapshot(v);
  if (!view_access::can_continue(v, g2))
    return 4;
#else
  // Linux does not promise to detect close+reopen at the same address.
  auto g2 = view_access::snapshot(v);
  if (!view_access::can_continue(v, g2))
    return 5;
#endif
  return 0;
}

// G04-FA: call_some/run_batch receives 3 packets with limit 1 per round; the
// condition sees totals 0, 1, 2; a first-round limit 0 on a NON-EMPTY queue
// must leave the ready head packet unconsumed and the slot untouched.
int run_g04() {
  auto fail = [](const char* group, int code, const char* what,
                 const std::string& expected, const std::string& actual) {
    std::fprintf(stderr,
                 "G04 [%s] FAIL code=%d field=%s expected=%s actual=%s\n",
                 group, code, what, expected.c_str(), actual.c_str());
    return code;
  };
  auto len_text = [](std::size_t n) { return std::to_string(n); };
  auto ep_text = [](const udp::endpoint& ep) {
    return ep.address().to_string() + ":" + std::to_string(ep.port());
  };
  auto hex2 = [](unsigned char c) {
    static const char* digits = "0123456789abcdef";
    std::string s(2, '0');
    s[0] = digits[(c >> 4) & 0xf];
    s[1] = digits[c & 0xf];
    return s;
  };
  auto byte_text = [&](char c) {
    const unsigned char u = static_cast<unsigned char>(c);
    if (u >= 32 && u < 127)
      return std::string(1, c);
    return "0x" + hex2(u);
  };

  asio::io_context io;
  const udp::endpoint loopback(asio::ip::address_v4::loopback(), 0);
  socket_t sender(io, loopback);
  socket_t receiver(io, loopback);
  udp_mmsg_view v(receiver);
  const udp::endpoint sender_ep = sender.local_endpoint();

  for (int i = 0; i < 3; ++i) {
    const std::array<char, 1> p{static_cast<char>('a' + i)};
    const std::size_t sent =
        sender.send_to(asio::buffer(p), receiver.local_endpoint());
    if (sent != 1)
      return fail("limit-1", 1, "native send length", "1", len_text(sent));
  }

  std::array<std::array<char, 4>, 3> storage{};
  std::array<recv_desc, 3> msgs{};
  for (std::size_t i = 0; i < msgs.size(); ++i)
    msgs[i].buffers = asio::buffer(storage[i]);

  std::vector<std::size_t> seen;
  std::vector<asio::error_code> seen_ec;
  auto cond = [&](const asio::error_code& c, std::size_t total) -> std::size_t {
    seen.push_back(total);
    seen_ec.push_back(c);
    return 1; // one packet per round
  };
  asio::error_code ec;
  const auto n =
      run_batch<kind::recv_from>(v, std::span<recv_desc>(msgs), 0, cond, ec);
  const std::string ec_s = mmsg_test::ec_text(ec);
  std::string trace_text = "[";
  for (std::size_t i = 0; i < seen.size(); ++i) {
    if (i)
      trace_text += ",";
    trace_text += len_text(seen[i]);
  }
  trace_text += "]";
  std::string trace_ec_text = "[";
  for (std::size_t i = 0; i < seen_ec.size(); ++i) {
    if (i)
      trace_ec_text += ",";
    trace_ec_text += mmsg_test::ec_text(seen_ec[i]);
  }
  trace_ec_text += "]";
  const std::string payload_text =
      byte_text(storage[0][0]) + "," + byte_text(storage[1][0]) + "," +
      byte_text(storage[2][0]);
  std::fprintf(stderr,
               "G04 [limit-1] run_batch=(%s,%zu) expected=(ok,3) "
               "condition_calls=%zu trace=%s expected_trace=[0,1,2] "
               "condition_ecs=%s payloads=%s expected_payloads=a,b,c\n",
               ec_s.c_str(), n, seen.size(), trace_text.c_str(),
               trace_ec_text.c_str(), payload_text.c_str());
  if (ec || n != 3)
    return fail("limit-1", 2, "run_batch (ec,count)", "ok/3",
                ec_s + "/" + len_text(n));
  // First round starts at total 0; the loop stops when the cursor is exhausted
  // so the condition sees 0, 1, 2.
  if (seen.size() != 3)
    return fail("limit-1", 3, "condition trace length", "3",
                len_text(seen.size()) + " trace=" + trace_text);
  for (std::size_t i = 0; i < seen.size(); ++i) {
    if (seen[i] != i)
      return fail("limit-1", 3, "condition trace element",
                  len_text(i), len_text(seen[i]) + " at index=" + len_text(i) +
                      " trace=" + trace_text);
  }
  for (std::size_t i = 0; i < seen_ec.size(); ++i) {
    if (seen_ec[i])
      return fail("limit-1", 4, "condition ec", "ok",
                  mmsg_test::ec_text(seen_ec[i]) + " at index=" +
                      len_text(i) + " ecs=" + trace_ec_text);
  }
  if (std::string_view(storage[0].data(), 1) != "a" ||
      std::string_view(storage[1].data(), 1) != "b" ||
      std::string_view(storage[2].data(), 1) != "c")
    return fail("limit-1", 5, "payloads", "a,b,c", payload_text);

  // First-round limit 0 on a ready, non-empty queue: pass a NON-EMPTY
  // one-slot array; check the slot snapshot before and after, then verify the
  // natively posted tag is still the first readable datagram.
  {
    const std::array<char, 3> tag{'t', 'a', 'g'};
    const std::size_t tsent =
        sender.send_to(asio::buffer(tag), receiver.local_endpoint());
    if (tsent != tag.size())
      return fail("limit-0", 10, "native tag send length", "3",
                  len_text(tsent));
    const std::size_t avail = receiver.available();
    if (avail != tag.size())
      return fail("limit-0", 11, "receiver available", "3",
                  len_text(avail));

    std::array<char, 4> s2{};
    std::array<recv_desc, 1> m2{};
    m2[0].buffers = asio::buffer(s2);
    m2[0].bytes_transferred = 1234;
    m2[0].flags = 6;
    const udp::endpoint wrong(asio::ip::address_v4::loopback(), 3);
    m2[0].source = wrong;
    const auto saved_bytes = m2[0].bytes_transferred;
    const auto saved_flags = m2[0].flags;
    const auto saved_source = m2[0].source;
    std::vector<std::pair<asio::error_code, std::size_t>> zero_seen;
    auto zero = [&](const asio::error_code& c, std::size_t total) -> std::size_t {
      zero_seen.emplace_back(c, total);
      return 0;
    };
    asio::error_code ec2;
    const auto n2 =
        run_batch<kind::recv_from>(v, std::span<recv_desc>(m2), 0, zero, ec2);
    const std::string ec2_s = mmsg_test::ec_text(ec2);
    std::string zero_trace = "[";
    for (std::size_t i = 0; i < zero_seen.size(); ++i) {
      if (i)
        zero_trace += ",";
      zero_trace += "(" + mmsg_test::ec_text(zero_seen[i].first) + "," +
                    len_text(zero_seen[i].second) + ")";
    }
    zero_trace += "]";
    const bool snapshot_same = m2[0].bytes_transferred == saved_bytes &&
                               m2[0].flags == saved_flags &&
                               m2[0].source == saved_source;

    // Native non-blocking receive_from twice: tag first, then would_block.
    receiver.non_blocking(true);
    std::array<char, 8> probe_buf{};
    udp::endpoint from;
    asio::error_code probe_ec;
    const auto pn =
        receiver.receive_from(asio::buffer(probe_buf), from, 0, probe_ec);
    const std::string first_ec = mmsg_test::ec_text(probe_ec);
    const std::size_t first_n = pn;
    const udp::endpoint first_from = from;
    std::string first_text;
    for (std::size_t k = 0; k < first_n && k < probe_buf.size(); ++k) {
      if (k)
        first_text += ",";
      first_text += byte_text(probe_buf[k]);
    }
    std::array<char, 8> second_buf{};
    udp::endpoint second_from;
    asio::error_code second_ec;
    receiver.receive_from(asio::buffer(second_buf), second_from, 0, second_ec);
    const std::string second_ec_s = mmsg_test::ec_text(second_ec);
    receiver.non_blocking(false);

    std::fprintf(stderr,
                 "G04 [limit-0] tag_sent=%zu available=%zu run_batch=(%s,%zu) "
                 "expected=(ok,0) condition_calls=%zu trace=%s "
                 "expected_trace=[(ok,0)] snapshot_unchanged=%d "
                 "slot=(bytes=%zu flags=%d source=%s) native1=(%s,%zu,%s,%s) "
                 "expected_native1=(ok,3,tag,%s) native2=%s "
                 "expected_native2=would_block\n",
                 tsent, avail, ec2_s.c_str(), n2, zero_seen.size(),
                 zero_trace.c_str(), snapshot_same ? 1 : 0,
                 m2[0].bytes_transferred, static_cast<int>(m2[0].flags),
                 ep_text(m2[0].source).c_str(), first_ec.c_str(), first_n,
                 first_text.c_str(), ep_text(first_from).c_str(),
                 ep_text(sender_ep).c_str(), second_ec_s.c_str());
    if (n2 != 0 || ec2)
      return fail("limit-0", 12, "run_batch (ec,count)", "ok/0",
                  ec2_s + "/" + len_text(n2));
    if (zero_seen.size() != 1 || zero_seen[0].first ||
        zero_seen[0].second != 0)
      return fail("limit-0", 13, "condition call", "1x(ok,0)",
                  "size=" + len_text(zero_seen.size()) + " trace=" +
                      zero_trace);
    if (m2[0].bytes_transferred != saved_bytes ||
        m2[0].flags != saved_flags ||
        m2[0].source != saved_source)
      return fail("limit-0", 14, "slot snapshot",
                  "bytes=" + len_text(saved_bytes) + " flags=" +
                      len_text(static_cast<std::size_t>(saved_flags)) +
                      " source=" + ep_text(saved_source),
                  "bytes=" + len_text(m2[0].bytes_transferred) +
                      " flags=" + len_text(static_cast<std::size_t>(m2[0].flags)) +
                      " source=" + ep_text(m2[0].source));
    if (probe_ec || pn != 3 ||
        std::string_view(probe_buf.data(), 3) != "tag" || from != sender_ep)
      return fail("limit-0", 15, "native first read",
                  "ok/3/tag/" + ep_text(sender_ep),
                  first_ec + "/" + len_text(first_n) + "/" + first_text + "/" +
                      ep_text(first_from));
    if (second_ec != asio::error::would_block)
      return fail("limit-0", 16, "native second read", "would_block",
                  second_ec_s);
  }

  return 0;
}

// G05-FA: sync sendmmsg_to with transfer_exactly(1) over a real 12-item input
// sends only the first item; the other 11 length sentinels stay unchanged and
// the second destination receives nothing.
int run_g05() {
  auto fail = [](const char* group, int code, const char* what,
                 const std::string& expected, const std::string& actual) {
    std::fprintf(stderr,
                 "G05 [%s] FAIL code=%d field=%s expected=%s actual=%s\n",
                 group, code, what, expected.c_str(), actual.c_str());
    return code;
  };
  auto len_text = [](std::size_t n) { return std::to_string(n); };
  auto ep_text = [](const udp::endpoint& ep) {
    return ep.address().to_string() + ":" + std::to_string(ep.port());
  };
  auto hex2 = [](unsigned char c) {
    static const char* digits = "0123456789abcdef";
    std::string s(2, '0');
    s[0] = digits[(c >> 4) & 0xf];
    s[1] = digits[c & 0xf];
    return s;
  };
  auto bytes_text = [&](const char* p, std::size_t n) {
    std::string s;
    for (std::size_t i = 0; i < n; ++i) {
      if (i)
        s += ",";
      s += "0x" + hex2(static_cast<unsigned char>(p[i]));
    }
    s += " ascii=";
    s.append(p, n);
    return s;
  };

  asio::io_context io;
  const udp::endpoint loopback(asio::ip::address_v4::loopback(), 0);
  socket_t sender(io, loopback);
  socket_t recv1(io, loopback);
  socket_t recv2(io, loopback);
  udp_mmsg_view v(sender);
  const udp::endpoint sender_ep = sender.local_endpoint();

  // 12 items, independent payloads that live until after the call returns.
  // The first item is "one" (3 bytes) so the peer check below can verify it.
  std::array<std::array<char, 3>, 12> payloads{};
  payloads[0] = {'o', 'n', 'e'};
  for (std::size_t i = 1; i < payloads.size(); ++i)
    payloads[i] = {static_cast<char>('a' + static_cast<int>(i)),
                   static_cast<char>('b' + static_cast<int>(i)),
                   static_cast<char>('c' + static_cast<int>(i))};
  std::array<send_desc, 12> msgs{};
  std::array<std::size_t, 12> sentinels{};
  for (std::size_t i = 0; i < msgs.size(); ++i) {
    msgs[i].buffers = asio::buffer(payloads[i]);
    msgs[i].destination = (i == 0) ? recv1.local_endpoint()
                                   : recv2.local_endpoint();
    sentinels[i] = 700 + i;
    msgs[i].bytes_transferred = sentinels[i];
  }

  asio::error_code ec;
  const auto n = asio::sendmmsg_to(v, msgs, asio::transfer_exactly(1), ec);
  const std::string ec_s = mmsg_test::ec_text(ec);
  const std::size_t first_bytes = msgs[0].bytes_transferred;
  std::size_t tail_checked = 0;
  long tail_first_bad = -1;
  std::size_t tail_bad_expected = 0;
  std::size_t tail_bad_actual = 0;
  for (std::size_t i = 1; i < msgs.size(); ++i) {
    ++tail_checked;
    if (msgs[i].bytes_transferred != sentinels[i] && tail_first_bad < 0) {
      tail_first_bad = static_cast<long>(i);
      tail_bad_expected = sentinels[i];
      tail_bad_actual = msgs[i].bytes_transferred;
    }
  }
  std::fprintf(stderr,
               "G05 [12-items] input_items=%zu sendmmsg_to=(%s,%zu) "
               "expected=(ok,1) first_bytes=%zu expected_first_bytes=3 "
               "tail_checked=%zu expected_tail_checked=11 "
               "tail_first_bad=%ld\n",
               msgs.size(), ec_s.c_str(), n, first_bytes, tail_checked,
               tail_first_bad);
  if (ec || n != 1)
    return fail("12-items", 1, "sendmmsg_to (ec,count)", "ok/1",
                ec_s + "/" + len_text(n));
  if (msgs[0].bytes_transferred != 3)
    return fail("12-items", 2, "first item bytes_transferred", "3",
                len_text(first_bytes));
  if (tail_first_bad >= 0)
    return fail("12-items", 3, "tail item bytes_transferred", "sentinel",
                "index=" + len_text(static_cast<std::size_t>(tail_first_bad)) +
                    " expected=" + len_text(tail_bad_expected) + " actual=" +
                    len_text(tail_bad_actual));

  // recv1: exactly "one" (3 bytes) from sender, then would_block.
  recv1.non_blocking(true);
  std::array<char, 8> b1{};
  udp::endpoint from1;
  asio::error_code e1;
  const auto r1n = recv1.receive_from(asio::buffer(b1), from1, 0, e1);
  const std::string r1_ec = mmsg_test::ec_text(e1);
  const std::size_t r1_len = r1n;
  const std::string r1_text(
      b1.data(), r1_len < b1.size() ? r1_len : b1.size());
  const udp::endpoint r1_from = from1;
  std::array<char, 8> b1_second{};
  udp::endpoint from1_second;
  asio::error_code e1_second;
  recv1.receive_from(asio::buffer(b1_second), from1_second, 0, e1_second);
  const std::string r1_second_ec = mmsg_test::ec_text(e1_second);
  std::fprintf(stderr,
               "G05 [12-items] recv1_first=(%s,%zu,%s,%s) "
               "expected=(ok,3,one,%s) recv1_second=%s "
               "expected_second=would_block\n",
               r1_ec.c_str(), r1_len,
               bytes_text(r1_text.data(), r1_text.size()).c_str(),
               ep_text(r1_from).c_str(), ep_text(sender_ep).c_str(),
               r1_second_ec.c_str());
  if (e1 || r1n != 3 || std::string_view(b1.data(), 3) != "one" ||
      from1 != sender_ep)
    return fail("12-items", 4, "recv1 first read",
                "ok/3/one/" + ep_text(sender_ep),
                r1_ec + "/" + len_text(r1_len) + "/" +
                    bytes_text(r1_text.data(), r1_text.size()) + "/" +
                    ep_text(r1_from));
  if (e1_second != asio::error::would_block)
    return fail("12-items", 5, "recv1 second read", "would_block",
                r1_second_ec);

  // recv2: first read is already would_block (nothing sent to it).
  recv2.non_blocking(true);
  std::array<char, 8> b2{};
  udp::endpoint from2;
  asio::error_code e2;
  const auto r2n = recv2.receive_from(asio::buffer(b2), from2, 0, e2);
  const std::string r2_ec = mmsg_test::ec_text(e2);
  const std::size_t r2_len = r2n;
  const std::string r2_text(
      b2.data(), r2_len < b2.size() ? r2_len : b2.size());
  std::fprintf(stderr,
               "G05 [12-items] recv2_first=%s expected=would_block "
               "(read_len=%zu content=%s)\n",
               r2_ec.c_str(), r2_len,
               bytes_text(r2_text.data(), r2_text.size()).c_str());
  if (e2 != asio::error::would_block)
    return fail("12-items", 6, "recv2 first read", "would_block", r2_ec);
  recv2.non_blocking(false);
  recv1.non_blocking(false);

  // Non-zero flags: throwing and ec versions agree.
  {
    std::array<send_desc, 1> one{};
    one[0].buffers = asio::buffer(payloads[0]);
    one[0].destination = recv1.local_endpoint();
    asio::error_code fec;
    const auto fn =
        asio::sendmmsg_to(v, one, asio::socket_base::message_peek, fec);
    const std::string fec_s = mmsg_test::ec_text(fec);
    bool threw = false;
    std::string thrown_ec = "none";
    try {
      (void)asio::sendmmsg_to(v, one, asio::socket_base::message_peek);
    } catch (const asio::system_error& e) {
      threw = (e.code() == asio::error::invalid_argument);
      thrown_ec = mmsg_test::ec_text(e.code());
    }
    std::fprintf(stderr,
                 "G05 [flags] ec_overload=(%s,%zu) expected=(invalid_argument,0) "
                 "throwing_overload_threw=%d caught_ec=%s "
                 "expected_caught=invalid_argument\n",
                 fec_s.c_str(), fn, threw ? 1 : 0, thrown_ec.c_str());
    if (fn != 0 || fec != asio::error::invalid_argument)
      return fail("flags", 7, "sendmmsg_to flags (count,ec)",
                  "0/invalid_argument", len_text(fn) + "/" + fec_s);
    if (!threw)
      return fail("flags", 8, "throwing overload", "invalid_argument",
                  "no throw or wrong code caught_ec=" + thrown_ec);
  }

  return 0;
}

// G06: sync recvmmsg_from for 12 packets with transfer_all; transfer_at_least(2)
// may exceed 2; user non-blocking with 1 packet returns (would_block, 1).
int run_g06() {
  asio::io_context io;
  const udp::endpoint loopback(asio::ip::address_v4::loopback(), 0);
  socket_t sender(io, loopback);
  socket_t receiver(io, loopback);
  udp_mmsg_view v(receiver);

  // 12 packets, transfer_all.
  {
    for (int i = 0; i < 12; ++i) {
      const std::array<char, 1> p{static_cast<char>(i)};
      sender.send_to(asio::buffer(p), receiver.local_endpoint());
    }
    std::array<std::array<char, 4>, 12> storage{};
    std::array<recv_desc, 12> msgs{};
    for (std::size_t i = 0; i < msgs.size(); ++i)
      msgs[i].buffers = asio::buffer(storage[i]);
    asio::error_code ec;
    auto n = asio::recvmmsg_from(v, msgs, asio::transfer_all(), ec);
    if (ec || n != 12)
      return 1;
    for (std::size_t i = 0; i < 12; ++i) {
      if (msgs[i].bytes_transferred != 1 || storage[i][0] != static_cast<char>(i))
        return 2;
    }
  }

  // transfer_at_least(2) with 4 queued packets returns at least 2 and at most 4
  // (all queued in one round).
  {
    for (int i = 0; i < 4; ++i) {
      const std::array<char, 1> p{static_cast<char>(i)};
      sender.send_to(asio::buffer(p), receiver.local_endpoint());
    }
    std::array<std::array<char, 4>, 8> storage{};
    std::array<recv_desc, 8> msgs{};
    for (std::size_t i = 0; i < msgs.size(); ++i)
      msgs[i].buffers = asio::buffer(storage[i]);
    asio::error_code ec;
    auto n = asio::recvmmsg_from(v, msgs, asio::transfer_at_least(2), ec);
    if (ec || n < 2 || n > 4)
      return 3;
  }

  // User non-blocking with one packet: returns (would_block, 1).
  {
    const std::array<char, 1> p{'z'};
    sender.send_to(asio::buffer(p), receiver.local_endpoint());
    receiver.non_blocking(true);
    std::array<std::array<char, 4>, 4> storage{};
    std::array<recv_desc, 4> msgs{};
    for (std::size_t i = 0; i < msgs.size(); ++i)
      msgs[i].buffers = asio::buffer(storage[i]);
    asio::error_code ec;
    auto n = asio::recvmmsg_from(v, msgs, asio::transfer_all(), ec);
    if (n != 1 || ec != asio::error::would_block)
      return 4;
  }

  return 0;
}

// G07: internal async state machine, three rounds of one packet, outer
// callback once; first-round 0 uses finish_immediately (not synchronous).
int run_g07() {
  asio::io_context io;
  const udp::endpoint loopback(asio::ip::address_v4::loopback(), 0);
  socket_t sender(io, loopback);
  socket_t receiver(io, loopback);
  udp_mmsg_view v(receiver);

  for (int i = 0; i < 3; ++i) {
    const std::array<char, 1> p{static_cast<char>('a' + i)};
    sender.send_to(asio::buffer(p), receiver.local_endpoint());
  }
  std::array<std::array<char, 4>, 3> storage{};
  std::array<recv_desc, 3> msgs{};
  for (std::size_t i = 0; i < msgs.size(); ++i)
    msgs[i].buffers = asio::buffer(storage[i]);

  state st;
  handler h{&st};
  auto cond = [](const asio::error_code&, std::size_t) -> std::size_t {
    return 1;
  };
  asio::async_initiate<handler, void(asio::error_code, std::size_t)>(
      initiate_batch<kind::recv_from, udp_mmsg_view>{v}, h,
      std::span<recv_desc>(msgs), 0, cond);
  if (st.calls != 0)
    return 1;
  io.run();
  if (st.calls != 1 || st.ec || st.count != 3)
    return 2;

  // First-round 0: finish_immediately must not call synchronously.
  {
    io.restart();
    std::array<char, 4> s2{};
    std::array<recv_desc, 1> m2{};
    m2[0].buffers = asio::buffer(s2);
    state st2;
    handler h2{&st2};
    auto zero = [](const asio::error_code&, std::size_t) -> std::size_t {
      return 0;
    };
    asio::async_initiate<handler, void(asio::error_code, std::size_t)>(
        initiate_batch<kind::recv_from, udp_mmsg_view>{v}, h2,
        std::span<recv_desc>(m2), 0, zero);
    if (st2.calls != 0)
      return 3;
    io.run();
    if (st2.calls != 1 || st2.ec || st2.count != 0)
      return 4;
  }

  return 0;
}

// G08-local allocator: carries an external state pointer across rebinds;
// identity is compared by pointer. Each allocate/deallocate bumps only the
// state object it points to.
struct g08_alloc_state {
  int allocs = 0;
  int frees = 0;
};

template <class T>
struct g08_allocator {
  using value_type = T;
  g08_alloc_state* state = nullptr;

  g08_allocator() = default;
  explicit g08_allocator(g08_alloc_state* s) noexcept : state(s) {}
  template <class U>
  g08_allocator(const g08_allocator<U>& other) noexcept
      : state(other.state) {}

  T* allocate(std::size_t n) {
    if (state)
      ++state->allocs;
    void* p = std::malloc(n * sizeof(T));
    if (!p)
      throw std::bad_alloc();
    return static_cast<T*>(p);
  }
  void deallocate(T* p, std::size_t) noexcept {
    if (state)
      ++state->frees;
    std::free(p);
  }
  template <class U>
  bool operator==(const g08_allocator<U>& other) const noexcept {
    return state == other.state;
  }
  template <class U>
  bool operator!=(const g08_allocator<U>& other) const noexcept {
    return state != other.state;
  }
};

// G08: continuation/associator via bind_executor with a counting allocator,
// custom immediate executor; first round respects the original handler,
// subsequent rounds are continuations; a filtered cancellation slot is used.
int run_g08() {
  // associator get: both overloads forward to the handler's executor.
  {
    asio::io_context io;
    const udp::endpoint loopback(asio::ip::address_v4::loopback(), 0);
    socket_t s(io, loopback);
    udp_mmsg_view v(s);
    auto strand = asio::make_strand(io);
    auto bound = asio::bind_executor(strand, [](asio::error_code, std::size_t) {});
    using bound_t = decltype(bound);
    std::array<char, 4> storage{};
    std::array<recv_desc, 1> msgs{};
    msgs[0].buffers = asio::buffer(storage);

    using cond_t = asio::detail::transfer_all_t;
    using op_t = batch_op<kind::recv_from, udp_mmsg_view, recv_desc, cond_t,
                          bound_t>;
    cond_t cond{};
    bound_t h = bound;
    op_t op(v, std::span<recv_desc>(msgs), 0, cond, h);
    // Both associator::get overloads forward to the handler's executor.
    using assoc_t = asio::associator<asio::associated_executor, op_t,
                                     asio::any_io_executor>;
    auto ex1 = assoc_t::get(op);
    auto ex2 = assoc_t::get(op, asio::any_io_executor(strand));
    static_assert(std::is_same_v<decltype(ex1), decltype(ex2)>);
    (void)ex1;
    (void)ex2;

    // Filtered cancellation slot is exposed, not the raw user slot.
    auto sig = asio::cancellation_signal();
    auto handler_with_slot = asio::bind_cancellation_slot(sig.slot(), bound);
    using slot_handler_t = decltype(handler_with_slot);
    using op2_t = batch_op<kind::recv_from, udp_mmsg_view, recv_desc, cond_t,
                           slot_handler_t>;
    slot_handler_t h2 = handler_with_slot;
    op2_t op2(v, std::span<recv_desc>(msgs), 0, cond, h2);
    auto slot = op2.get_cancellation_slot();
    if (!slot.is_connected())
      return 1;
  }

  // FL03-R2: actual associated object identity (same-type distinct strands,
  // allocators compared by external state pointer, immediate executors) and
  // the filtered child cancellation slot obtained through
  // asio::get_associated_cancellation_slot(op2). Every identity comparison
  // and each cancellation emit prints its real values.
  {
    asio::io_context io;
    asio::io_context other;
    const udp::endpoint loopback(asio::ip::address_v4::loopback(), 0);
    socket_t s(io, loopback);
    udp_mmsg_view v(s);
    auto strand_a = asio::make_strand(io);
    auto strand_b = asio::make_strand(io);
    if (strand_a == strand_b) {
      std::fprintf(stderr,
                   "G08 [FL03:strand] expected distinct strands; got equal\n");
      return 30; // must be distinct
    }

    g08_alloc_state state_a;
    g08_alloc_state state_b;
    // Same allocator type <char>, distinct external states A and B.
    g08_allocator<char> alloc_a(&state_a);
    g08_allocator<char> alloc_b(&state_b);
    if (alloc_a.state == alloc_b.state) {
      std::fprintf(stderr,
                   "G08 [FL03:allocator] A and B must differ; both=%p\n",
                   static_cast<void*>(alloc_a.state));
      return 43; // A and B must be different states
    }
    std::fprintf(stderr,
                 "G08 [FL03] states A=%p B=%p A!=B=%d\n",
                 static_cast<void*>(&state_a), static_cast<void*>(&state_b),
                 (&state_a != &state_b) ? 1 : 0);

    auto imm_a = asio::bind_immediate_executor(
        io.get_executor(),
        asio::bind_allocator(
            alloc_a, asio::bind_executor(strand_a, [](asio::error_code, std::size_t) {})));
    using bound_t = decltype(imm_a);
    auto imm_b = asio::bind_immediate_executor(
        other.get_executor(), asio::bind_executor(strand_b, [](asio::error_code, std::size_t) {}));
    (void)imm_b;

    std::array<char, 4> storage{};
    std::array<recv_desc, 1> msgs{};
    msgs[0].buffers = asio::buffer(storage);
    using cond_t = asio::detail::transfer_all_t;
    cond_t cond{};
    using op_t = batch_op<kind::recv_from, udp_mmsg_view, recv_desc, cond_t,
                          bound_t>;
    bound_t h = imm_a;
    op_t op(v, std::span<recv_desc>(msgs), 0, cond, h);

    // associated_executor: both get overloads select strand A; candidate B
    // is ignored.
    using assoc_ex_t = asio::associator<asio::associated_executor, op_t,
                                        asio::any_io_executor>;
    auto ex_op = assoc_ex_t::get(op);
    auto ex_b = assoc_ex_t::get(op, asio::any_io_executor(strand_b));
    const bool ex_op_is_a = (ex_op == asio::any_io_executor(strand_a));
    const bool ex_b_is_a = (ex_b == asio::any_io_executor(strand_a));
    const bool ex_a_eq_b =
        (asio::any_io_executor(strand_a) == asio::any_io_executor(strand_b));
    std::fprintf(stderr,
                 "G08 [FL03:executor] get(op)==A:%d get(op,B)==A:%d "
                 "A==B:%d expected=(1,1,0)\n",
                 ex_op_is_a ? 1 : 0, ex_b_is_a ? 1 : 0, ex_a_eq_b ? 1 : 0);
    if (!ex_op_is_a)
      return 31;
    if (!ex_b_is_a)
      return 32;
    if (ex_a_eq_b)
      return 44;

    // associated_allocator: same allocator type <char>, distinct external
    // states. Identity is the state pointer; get(op) and get(op, B) must
    // both return state A, and each allocate/free must touch only A.
    using assoc_al_t = asio::associator<asio::associated_allocator, op_t,
                                        g08_allocator<char>>;
    auto al_op = assoc_al_t::get(op);
    auto al_b = assoc_al_t::get(op, alloc_b);
    static_assert(std::is_same_v<decltype(al_op), g08_allocator<char>>);
    static_assert(std::is_same_v<decltype(al_b), g08_allocator<char>>);
    const bool al_op_is_a = (al_op.state == &state_a);
    const bool al_b_is_a = (al_b.state == &state_a);
    std::fprintf(stderr,
                 "G08 [FL03:allocator] get(op).state=%p A=%p match=%d; "
                 "get(op,B).state=%p B=%p match_A=%d expected=(1,1)\n",
                 static_cast<void*>(al_op.state), static_cast<void*>(&state_a),
                 al_op_is_a ? 1 : 0, static_cast<void*>(al_b.state),
                 static_cast<void*>(&state_b), al_b_is_a ? 1 : 0);
    if (!al_op_is_a)
      return 45;
    if (!al_b_is_a)
      return 46;
    // Self-check: a directly used B touches only B's counters.
    {
      const int a0 = state_a.allocs;
      const int b0 = state_b.allocs;
      auto* pb = alloc_b.allocate(1);
      const int a1 = state_a.allocs;
      const int b1 = state_b.allocs;
      if (b1 != b0 + 1 || a1 != a0) {
        std::fprintf(stderr,
                     "G08 [FL03:direct-B] allocate: A delta=%d expected 0, "
                     "B delta=%d expected 1\n",
                     a1 - a0, b1 - b0);
        return 47;
      }
      alloc_b.deallocate(pb, 1);
      const int af0 = state_a.frees;
      const int bf0 = state_b.frees;
      std::fprintf(stderr,
                   "G08 [FL03:direct-B] after allocate: A=%d/%d B=%d/%d\n",
                   state_a.allocs, state_a.frees, state_b.allocs,
                   state_b.frees);
      (void)af0;
      (void)bf0;
    }
    // Baseline, then two alloc/free pairs through the selected allocators:
    // A must gain 2 allocs + 2 frees, B must stay at its baseline (1/1).
    const int a_allocs_before = state_a.allocs;
    const int a_frees_before = state_a.frees;
    const int b_allocs_before = state_b.allocs;
    const int b_frees_before = state_b.frees;
    auto* pa = al_op.allocate(1);
    auto* qa = al_b.allocate(1);
    const int a_allocs_delta = state_a.allocs - a_allocs_before;
    const int b_allocs_delta = state_b.allocs - b_allocs_before;
    if (a_allocs_delta != 2 || b_allocs_delta != 0) {
      std::fprintf(stderr,
                   "G08 [FL03:delta] allocate: A=%d expected 2, B=%d "
                   "expected 0\n",
                   a_allocs_delta, b_allocs_delta);
      return 39;
    }
    al_op.deallocate(pa, 1);
    al_b.deallocate(qa, 1);
    const int a_frees_delta = state_a.frees - a_frees_before;
    const int b_frees_delta = state_b.frees - b_frees_before;
    std::fprintf(stderr,
                 "G08 [FL03:delta] A alloc/free=%d/%d B alloc/free=%d/%d "
                 "expected A=2/2 B=0/0\n",
                 a_allocs_delta, a_frees_delta, b_allocs_delta, b_frees_delta);
    if (a_frees_delta != 2 || b_frees_delta != 0)
      return 49;

    // associated_immediate_executor: the bound immediate executor (io) is
    // selected; candidate other's executor is ignored.
    using assoc_imm_t = asio::associator<asio::associated_immediate_executor,
                                         op_t,
                                         asio::any_io_executor>;
    auto imm_sel = assoc_imm_t::get(op);
    auto imm_sel_b = assoc_imm_t::get(op, asio::any_io_executor(other.get_executor()));
    const bool imm_sel_is_io =
        (imm_sel == asio::any_io_executor(io.get_executor()));
    const bool imm_sel_b_is_io =
        (imm_sel_b == asio::any_io_executor(io.get_executor()));
    const bool imm_is_other =
        (imm_sel == asio::any_io_executor(other.get_executor()));
    std::fprintf(stderr,
                 "G08 [FL03:immediate] get(op)==io:%d get(op,other)==io:%d "
                 "selected==other:%d expected=(1,1,0)\n",
                 imm_sel_is_io ? 1 : 0, imm_sel_b_is_io ? 1 : 0,
                 imm_is_other ? 1 : 0);
    if (!imm_sel_is_io)
      return 40;
    if (!imm_sel_b_is_io)
      return 41;
    if (imm_is_other)
      return 42;

    // Filtered child cancellation slot: one fresh signal/op per cancellation
    // type. The child slot is obtained through the real associated query
    // path asio::get_associated_cancellation_slot(op2); it differs from the
    // parent slot; pure total is filtered out, partial and terminal pass
    // through once each.
    auto make_child_slot = [&](const char* label,
                               asio::cancellation_signal& parent,
                               auto&& body) {
      auto bound_slot = asio::bind_cancellation_slot(
          parent.slot(),
          asio::bind_executor(strand_a, [](asio::error_code, std::size_t) {}));
      using slot_bound_t = decltype(bound_slot);
      using op2_t = batch_op<kind::recv_from, udp_mmsg_view, recv_desc, cond_t,
                             slot_bound_t>;
      slot_bound_t h2 = bound_slot;
      op2_t op2(v, std::span<recv_desc>(msgs), 0, cond, h2);
      auto child = asio::get_associated_cancellation_slot(op2);
      const bool connected = child.is_connected();
      const bool same_as_parent = (child == parent.slot());
      std::fprintf(stderr,
                   "G08 [FL03:cancel:%s] connected=%d child==parent=%d "
                   "expected=(1,0)\n",
                   label, connected ? 1 : 0, same_as_parent ? 1 : 0);
      if (!connected)
        return 33;
      if (same_as_parent)
        return 34; // must be a filtered child, not the raw parent slot
      return body(child);
    };

    // pure total: filtered out (received 0, prints "none").
    {
      asio::cancellation_signal parent;
      int received = 0;
      asio::cancellation_type_t got = asio::cancellation_type::none;
      int rc = make_child_slot("total", parent, [&](asio::cancellation_slot child) {
        child.assign([&](asio::cancellation_type_t t) {
          ++received;
          got = t;
        });
        parent.emit(asio::cancellation_type::total);
        return 0;
      });
      if (rc != 0)
        return rc;
      std::fprintf(stderr,
                   "G08 [FL03:cancel:total] emitted=total received=%d "
                   "type=%s expected=(0,none)\n",
                   received,
                   got == asio::cancellation_type::none ? "none" : "other");
      if (received != 0)
        return 35;
    }
    // partial: passes through exactly once.
    {
      asio::cancellation_signal parent;
      int received = 0;
      asio::cancellation_type_t got = asio::cancellation_type::none;
      int rc = make_child_slot("partial", parent, [&](asio::cancellation_slot child) {
        child.assign([&](asio::cancellation_type_t t) {
          ++received;
          got = t;
        });
        parent.emit(asio::cancellation_type::partial);
        return 0;
      });
      if (rc != 0)
        return rc;
      const bool type_ok = (got == asio::cancellation_type::partial);
      std::fprintf(stderr,
                   "G08 [FL03:cancel:partial] emitted=partial received=%d "
                   "type_ok=%d expected=(1,1)\n",
                   received, type_ok ? 1 : 0);
      if (received != 1 || !type_ok)
        return 36;
    }
    // terminal: passes through exactly once.
    {
      asio::cancellation_signal parent;
      int received = 0;
      asio::cancellation_type_t got = asio::cancellation_type::none;
      int rc = make_child_slot("terminal", parent, [&](asio::cancellation_slot child) {
        child.assign([&](asio::cancellation_type_t t) {
          ++received;
          got = t;
        });
        parent.emit(asio::cancellation_type::terminal);
        return 0;
      });
      if (rc != 0)
        return rc;
      const bool type_ok = (got == asio::cancellation_type::terminal);
      std::fprintf(stderr,
                   "G08 [FL03:cancel:terminal] emitted=terminal received=%d "
                   "type_ok=%d expected=(1,1)\n",
                   received, type_ok ? 1 : 0);
      if (received != 1 || !type_ok)
        return 37;
    }
    // Positive control: an unfiltered signal delivers pure total.
    {
      asio::cancellation_signal raw;
      int raw_received = 0;
      raw.slot().assign([&](asio::cancellation_type_t) { ++raw_received; });
      raw.emit(asio::cancellation_type::total);
      std::fprintf(stderr,
                   "G08 [FL03:cancel:raw] emitted=total received=%d "
                   "expected=1\n",
                   raw_received);
      if (raw_received != 1)
        return 38;
    }
  }

  // FL02-R2: first round queries the user's continuation hook and forwards
  // its return value; later rounds report true without querying. Both
  // configured values (false/true) are exercised two ways:
  //  (a) directly on an unstarted real batch_op via an unqualified ADL call
  //      `asio_handler_is_continuation(&op)` prints configured/got/queries/
  //      is_first_round and the return value must equal the configured value;
  //  (b) through the public two-packet, per-round-limit-1 API with a fresh
  //      record: saves queries/calls at initiation return, prints both real
  //      vectors, ec/n and calls after run.
  {
#if !defined(ASIO_HAS_HANDLER_HOOKS)
    // Cannot verify without handler hooks enabled; fail loudly rather than
    // reporting a false pass.
    std::fprintf(stderr,
                 "G08 [FL02] ASIO_HAS_HANDLER_HOOKS is not defined; the "
                 "continuation hook cannot be observed, refusing to pass\n");
    return 99;
#else
    for (bool configured : {false, true}) {
      // (a) Direct ADL check on an unstarted real batch_op.
      {
        asio::io_context io;
        const udp::endpoint loopback(asio::ip::address_v4::loopback(), 0);
        socket_t s(io, loopback);
        udp_mmsg_view v(s);
        std::array<char, 4> storage{};
        std::array<recv_desc, 1> msgs{};
        msgs[0].buffers = asio::buffer(storage);
        using cond_t = asio::detail::transfer_all_t;
        cond_t cond{};
        continuation_record rec;
        continuation_probe probe;
        probe.rec = &rec;
        probe.configured = configured;
        probe.st = nullptr;
        probe.last_total = nullptr;
        using op_t = batch_op<kind::recv_from, udp_mmsg_view, recv_desc,
                              cond_t, continuation_probe>;
        op_t op(v, std::span<recv_desc>(msgs), 0, cond, probe);
        const bool is_first = op.is_first_round();
        if (!is_first) {
          std::fprintf(stderr,
                       "G08 [adl configured=%d] is_first_round=0 expected=1\n",
                       configured ? 1 : 0);
          return 23;
        }
        const bool got = asio_handler_is_continuation(&op);
        const std::size_t queries_after = static_cast<std::size_t>(rec.queries);
        std::fprintf(stderr,
                     "G08 [adl configured=%d] got=%d queries=%zu "
                     "is_first_round=%d totals_at_query_size=%zu expected "
                     "got=%d queries=1\n",
                     configured ? 1 : 0, got ? 1 : 0, queries_after,
                     is_first ? 1 : 0, rec.totals_at_query.size(),
                     configured ? 1 : 0);
        if (got != configured)
          return 24; // constant true or constant false
        if (queries_after != 1) {
          std::fprintf(stderr,
                       "G08 [adl configured=%d] user hook queried %zu times; "
                       "expected exactly 1\n",
                       configured ? 1 : 0, queries_after);
          return 25;
        }
        if (!rec.totals_at_query.empty()) {
          std::fprintf(stderr,
                       "G08 [adl configured=%d] unexpected total_at_query "
                       "size=%zu\n",
                       configured ? 1 : 0, rec.totals_at_query.size());
          return 26;
        }
      }

      // (b) Public API: two packets, per-round limit 1, fresh record.
      asio::io_context io;
      const udp::endpoint loopback(asio::ip::address_v4::loopback(), 0);
      socket_t sender(io, loopback);
      socket_t receiver(io, loopback);
      udp_mmsg_view rv(receiver);

      const std::array<char, 1> p1{'a'};
      const std::array<char, 1> p2{'b'};
      sender.send_to(asio::buffer(p1), receiver.local_endpoint());
      sender.send_to(asio::buffer(p2), receiver.local_endpoint());

      std::array<std::array<char, 4>, 2> storage{};
      std::array<recv_desc, 2> rx{};
      rx[0].buffers = asio::buffer(storage[0]);
      rx[1].buffers = asio::buffer(storage[1]);

      continuation_record rec;
      state st;
      continuation_probe probe;
      probe.rec = &rec;
      probe.configured = configured;
      probe.st = &st;
      std::size_t total_track = 0;
      probe.last_total = &total_track;
      std::vector<std::size_t> condition_totals;

      auto cond = [&](const asio::error_code&, std::size_t total) -> std::size_t {
        total_track = total;
        condition_totals.push_back(total);
        return 1; // one packet per round
      };
      asio::async_recvmmsg_from(rv, rx, cond, probe);
      // Save the state at initiation return (before run).
      const int queries_after_init = rec.queries;
      const int calls_after_init = st.calls;
      const std::size_t trace_size_after_init = rec.totals_at_query.size();
      const std::size_t first_query_total_after_init =
          rec.totals_at_query.empty() ? 0 : rec.totals_at_query[0];
      std::fprintf(stderr,
                   "G08 [api configured=%d] at-initiation: queries=%d calls=%d "
                   "totals_at_query_size=%zu first_total=%zu "
                   "condition_size=%zu expected queries=1 calls=0\n",
                   configured ? 1 : 0, queries_after_init, calls_after_init,
                   trace_size_after_init, first_query_total_after_init,
                   condition_totals.size());
      if (queries_after_init != 1)
        return 21;
      if (calls_after_init != 0) {
        std::fprintf(stderr,
                     "G08 [api configured=%d] callback ran before run: "
                     "calls=%d expected=0\n",
                     configured ? 1 : 0, calls_after_init);
        return 27;
      }
      if (trace_size_after_init != 1 || first_query_total_after_init != 0) {
        std::fprintf(stderr,
                     "G08 [api configured=%d] totals_at_query at initiation "
                     "size=%zu first=%zu expected [0]\n",
                     configured ? 1 : 0, trace_size_after_init,
                     first_query_total_after_init);
        return 22;
      }
      io.run();
      // Print both real vectors after run.
      std::fprintf(stderr, "G08 [api configured=%d] totals_at_query=[",
                   configured ? 1 : 0);
      for (std::size_t i = 0; i < rec.totals_at_query.size(); ++i)
        std::fprintf(stderr, "%s%zu", i ? "," : "", rec.totals_at_query[i]);
      std::fprintf(stderr, "] condition_totals=[");
      for (std::size_t i = 0; i < condition_totals.size(); ++i)
        std::fprintf(stderr, "%s%zu", i ? "," : "", condition_totals[i]);
      std::fprintf(stderr, "] queries=%d calls=%d ec=%s n=%zu\n", rec.queries,
                   st.calls, mmsg_test::ec_text(st.ec).c_str(), st.count);
      if (st.calls != 1 || st.ec || st.count != 2) {
        std::fprintf(stderr,
                     "G08 [api configured=%d] final expected ({},2); got "
                     "calls=%d ec=%s n=%zu\n",
                     configured ? 1 : 0, st.calls,
                     mmsg_test::ec_text(st.ec).c_str(), st.count);
        return 20;
      }
      // Still exactly one query after run (second round did not re-query).
      if (rec.queries != 1) {
        std::fprintf(stderr,
                     "G08 [api configured=%d] after run queries=%d expected "
                     "1\n",
                     configured ? 1 : 0, rec.queries);
        return 21;
      }
      if (rec.totals_at_query.size() != 1 || rec.totals_at_query[0] != 0) {
        std::fprintf(stderr,
                     "G08 [api configured=%d] totals_at_query after run "
                     "size=%zu first=%zu expected [0]\n",
                     configured ? 1 : 0, rec.totals_at_query.size(),
                     rec.totals_at_query.empty() ? 0 : rec.totals_at_query[0]);
        return 22;
      }
      if (condition_totals.size() != 2 || condition_totals[0] != 0 ||
          condition_totals[1] != 1) {
        std::fprintf(stderr,
                     "G08 [api configured=%d] condition trace size=%zu "
                     "expected [0,1]\n",
                     configured ? 1 : 0, condition_totals.size());
        return 28;
      }
    }
#endif
  }
  return 0;
}

// G09: initiate_batch with a move-only handler; the condition is not called until
// start; destroying the temporary view does not dangle.
int run_g09() {
  asio::io_context io;
  const udp::endpoint loopback(asio::ip::address_v4::loopback(), 0);
  socket_t sender(io, loopback);
  socket_t receiver(io, loopback);

  const std::array<char, 2> payload{'m', 'v'};
  sender.send_to(asio::buffer(payload), receiver.local_endpoint());

  std::array<char, 4> storage{};
  std::array<recv_desc, 1> msgs{};
  msgs[0].buffers = asio::buffer(storage);

  struct move_only_handler {
    state* st;
    std::unique_ptr<int> token = std::make_unique<int>(1);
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

  state st;
  int cond_calls = 0;
  auto cond = [&](const asio::error_code&, std::size_t) -> std::size_t {
    ++cond_calls;
    return 1024;
  };
  // Temporary view is destroyed after initiation. The deferred token stores
  // the operation lazily; the condition is not called until it starts.
  asio::deferred_t token;
  auto op = asio::async_initiate<asio::deferred_t,
                                 void(asio::error_code, std::size_t)>(
      initiate_batch<kind::recv_from, udp_mmsg_view>{udp_mmsg_view(receiver)},
      token, std::span<recv_desc>(msgs), 0, cond);
  if (cond_calls != 0)
    return 1;
  std::move(op)(move_only_handler{&st});
  io.run();
  if (st.calls != 1 || st.ec || st.count != 1)
    return 2;
  if (cond_calls < 1)
    return 3;

  return 0;
}

// G10: async_sendmmsg_to with a custom per-round limit of 2 to 12 dynamic
// ports; total 12; each item length and received data checked.
int run_g10() {
  asio::io_context io;
  const udp::endpoint loopback(asio::ip::address_v4::loopback(), 0);
  socket_t sender(io, loopback);
  std::array<socket_t, 12> receivers = {
      socket_t(io, loopback), socket_t(io, loopback), socket_t(io, loopback),
      socket_t(io, loopback), socket_t(io, loopback), socket_t(io, loopback),
      socket_t(io, loopback), socket_t(io, loopback), socket_t(io, loopback),
      socket_t(io, loopback), socket_t(io, loopback), socket_t(io, loopback)};
  udp_mmsg_view v(sender);

  std::array<std::array<char, 2>, 12> payloads{};
  std::array<send_desc, 12> msgs{};
  for (std::size_t i = 0; i < msgs.size(); ++i) {
    payloads[i] = {static_cast<char>(i), static_cast<char>(i + 1)};
    msgs[i].buffers = asio::buffer(payloads[i]);
    msgs[i].destination = receivers[i].local_endpoint();
  }

  state st;
  auto cond = [](const asio::error_code&, std::size_t) -> std::size_t {
    return 2;
  };
  asio::async_sendmmsg_to(v, msgs, cond, handler{&st});
  io.run();
  if (st.calls != 1 || st.ec || st.count != 12)
    return 1;
  for (std::size_t i = 0; i < msgs.size(); ++i) {
    if (msgs[i].bytes_transferred != 2)
      return 2;
    std::array<char, 4> buf{};
    udp::endpoint from;
    if (receivers[i].receive_from(asio::buffer(buf), from) != 2)
      return 3;
    if (buf[0] != payloads[i][0] || buf[1] != payloads[i][1])
      return 4;
  }

  return 0;
}

// G11-FA: async_recvmmsg_from with 12 queued packets A..L, condition limits to 1;
// the first slot is filled, the other 11 slots keep their sentinels, and a
// native non-blocking receive reads B..L in order, then would_block.
int run_g11() {
  auto fail = [](const char* group, int code, const char* what,
                 const std::string& expected, const std::string& actual) {
    std::fprintf(stderr,
                 "G11 [%s] FAIL code=%d field=%s expected=%s actual=%s\n",
                 group, code, what, expected.c_str(), actual.c_str());
    return code;
  };
  auto len_text = [](std::size_t n) { return std::to_string(n); };
  auto ep_text = [](const udp::endpoint& ep) {
    return ep.address().to_string() + ":" + std::to_string(ep.port());
  };
  auto hex2 = [](unsigned char c) {
    static const char* digits = "0123456789abcdef";
    std::string s(2, '0');
    s[0] = digits[(c >> 4) & 0xf];
    s[1] = digits[c & 0xf];
    return s;
  };
  auto byte_text = [&](char c) {
    const unsigned char u = static_cast<unsigned char>(c);
    if (u >= 32 && u < 127)
      return std::string(1, c);
    return "0x" + hex2(u);
  };

  asio::io_context io;
  const udp::endpoint loopback(asio::ip::address_v4::loopback(), 0);
  socket_t sender(io, loopback);
  socket_t receiver(io, loopback);
  udp_mmsg_view v(receiver);
  const udp::endpoint sender_ep = sender.local_endpoint();

  for (int i = 0; i < 12; ++i) {
    const std::array<char, 1> p{static_cast<char>('A' + i)};
    const std::size_t sent =
        sender.send_to(asio::buffer(p), receiver.local_endpoint());
    if (sent != 1)
      return fail("12-slots", 1, "native send length", "1", len_text(sent));
  }
  std::array<std::array<char, 4>, 12> storage{};
  for (std::size_t i = 0; i < storage.size(); ++i)
    storage[i] = {'x', 'y', 'z', 'w'};
  std::array<recv_desc, 12> msgs{};
  const udp::endpoint wrong(asio::ip::address_v4::loopback(), 3);
  for (std::size_t i = 0; i < msgs.size(); ++i) {
    msgs[i].buffers = asio::buffer(storage[i]);
    msgs[i].bytes_transferred = 700 + i;
    msgs[i].flags = 7;
    msgs[i].source = wrong;
  }
  std::array<std::size_t, 12> saved_bytes{};
  std::array<int, 12> saved_flags{};
  std::array<std::array<char, 4>, 12> saved_storage{};
  for (std::size_t i = 0; i < msgs.size(); ++i) {
    saved_bytes[i] = msgs[i].bytes_transferred;
    saved_flags[i] = msgs[i].flags;
    saved_storage[i] = storage[i];
  }

  state st;
  asio::async_recvmmsg_from(v, msgs, asio::transfer_exactly(1), handler{&st});
  const int calls_before = st.calls;
  if (st.calls != 0)
    return fail("12-slots", 2, "callback on initiating stack", "0",
                len_text(static_cast<std::size_t>(st.calls)));
  io.run();
  const int calls_after = st.calls;
  const std::string ec_s = mmsg_test::ec_text(st.ec);
  const std::size_t count = st.count;
  const std::size_t first_bytes = msgs[0].bytes_transferred;
  const char first_char = storage[0][0];
  const unsigned first_flags = static_cast<unsigned>(msgs[0].flags);
  const udp::endpoint first_source = msgs[0].source;

  std::size_t tail_checked = 0;
  long tail_first_bad = -1;
  std::string tail_bad_field = "-";
  std::string tail_bad_expected = "-";
  std::string tail_bad_actual = "-";
  for (std::size_t i = 1; i < msgs.size(); ++i) {
    ++tail_checked;
    if (msgs[i].bytes_transferred != saved_bytes[i]) {
      tail_first_bad = static_cast<long>(i);
      tail_bad_field = "tail bytes";
      tail_bad_expected = len_text(saved_bytes[i]);
      tail_bad_actual = len_text(msgs[i].bytes_transferred);
    } else if (msgs[i].flags != saved_flags[i]) {
      tail_first_bad = static_cast<long>(i);
      tail_bad_field = "tail flags";
      tail_bad_expected =
          len_text(static_cast<std::size_t>(saved_flags[i]));
      tail_bad_actual = len_text(static_cast<std::size_t>(msgs[i].flags));
    } else if (msgs[i].source != wrong) {
      tail_first_bad = static_cast<long>(i);
      tail_bad_field = "tail source";
      tail_bad_expected = ep_text(wrong);
      tail_bad_actual = ep_text(msgs[i].source);
    } else if (storage[i] != saved_storage[i]) {
      tail_first_bad = static_cast<long>(i);
      tail_bad_field = "tail storage";
      std::string saved_disp;
      std::string actual_disp;
      for (std::size_t k = 0; k < saved_storage[i].size(); ++k) {
        if (k) {
          saved_disp += ",";
          actual_disp += ",";
        }
        saved_disp += byte_text(saved_storage[i][k]);
        actual_disp += byte_text(storage[i][k]);
      }
      tail_bad_expected = saved_disp;
      tail_bad_actual = actual_disp;
    }
    if (tail_first_bad >= 0)
      break;
  }

  std::fprintf(stderr,
               "G11 [12-slots] calls=%d->%d ec=%s count=%zu expected_count=1 "
               "first=(%s,%zu,flags=%u,%s) expected_first=(A,1,flags=0,%s) "
               "tail_checked=%zu expected_tail_checked=11 tail_first_bad=%ld\n",
               calls_before, calls_after, ec_s.c_str(), count,
               byte_text(first_char).c_str(), first_bytes, first_flags,
               ep_text(first_source).c_str(), ep_text(sender_ep).c_str(),
               tail_checked, tail_first_bad);
  if (st.calls != 1 || st.ec || st.count != 1)
    return fail("12-slots", 3, "completion (ec,count)", "ok/1",
                ec_s + "/" + len_text(count) + " calls=" +
                    std::to_string(calls_before) + "->" +
                    std::to_string(calls_after));
  if (first_bytes != 1 || first_char != 'A' || first_flags != 0 ||
      first_source != sender_ep)
    return fail("12-slots", 4, "first slot",
                "A/1/flags=0/" + ep_text(sender_ep),
                byte_text(first_char) + "/" + len_text(first_bytes) +
                    "/flags=" + len_text(first_flags) + "/" +
                    ep_text(first_source));
  if (tail_first_bad >= 0)
    return fail("12-slots", 5, tail_bad_field.c_str(), tail_bad_expected,
                tail_bad_actual + " at index=" +
                    len_text(static_cast<std::size_t>(tail_first_bad)));

  // Native non-blocking receives: B..L in order, then would_block.
  receiver.non_blocking(true);
  std::size_t native_checked = 0;
  std::string native_read;
  long native_first_bad = -1;
  for (int i = 1; i < 12; ++i) {
    std::array<char, 4> buf{};
    udp::endpoint from;
    asio::error_code ec;
    const auto rn =
        receiver.receive_from(asio::buffer(buf), from, 0, ec);
    const char want = static_cast<char>('A' + i);
    ++native_checked;
    native_read += (rn > 0) ? byte_text(buf[0]) : std::string("?");
    if (ec || rn != 1 || buf[0] != want || from != sender_ep) {
      native_first_bad = i;
      const std::string actual =
          mmsg_test::ec_text(ec) + "/" + len_text(rn) + "/" +
          (rn > 0 ? byte_text(buf[0]) : std::string("-")) + "/" +
          ep_text(from);
      std::fprintf(stderr,
                   "G11 [12-slots] native_reads=%zu read=%s expected=B..L "
                   "first_bad_index=%ld expected_packet=(%c,1,%s) "
                   "actual_packet=%s\n",
                   native_checked, native_read.c_str(), native_first_bad, want,
                   ep_text(sender_ep).c_str(), actual.c_str());
      receiver.non_blocking(false);
      return fail("12-slots", 6, "native tail packet",
                  std::string(1, want) + "/1/" + ep_text(sender_ep), actual);
    }
  }
  std::string empty_ec;
  {
    std::array<char, 4> buf{};
    udp::endpoint from;
    asio::error_code ec;
    receiver.receive_from(asio::buffer(buf), from, 0, ec);
    empty_ec = mmsg_test::ec_text(ec);
    std::fprintf(stderr,
                 "G11 [12-slots] native_reads=%zu read=%s expected=B..L "
                 "first_bad_index=%ld native_empty=%s expected_empty=would_block\n",
                 native_checked, native_read.c_str(), native_first_bad,
                 empty_ec.c_str());
    if (ec != asio::error::would_block) {
      receiver.non_blocking(false);
      return fail("12-slots", 7, "native empty read", "would_block", empty_ec);
    }
  }
  receiver.non_blocking(false);

  return 0;
}

// G12: async_sendmmsg/async_recvmmsg connected end-to-end, zero-byte between
// two normal packets, total 3, both outer callbacks once.
int run_g12() {
  asio::io_context io;
  const udp::endpoint loopback(asio::ip::address_v4::loopback(), 0);
  socket_t a(io, loopback);
  socket_t b(io, loopback);
  a.connect(b.local_endpoint());
  b.connect(a.local_endpoint());
  udp_mmsg_view av(a);
  udp_mmsg_view bv(b);

  std::array<char, 2> p1{'a', 'b'};
  std::array<char, 8> empty_storage{};
  std::array<char, 2> p3{'c', 'd'};
  using csend = asio::mmsg::send_message<std::vector<asio::const_buffer>>;
  std::array<csend, 3> tx{};
  tx[0].buffers = {asio::buffer(p1)};
  tx[1].buffers = {asio::buffer(empty_storage.data(), 0)};
  tx[2].buffers = {asio::buffer(p3)};

  std::array<std::array<char, 4>, 3> storage{};
  using crecv = asio::mmsg::recv_message<std::vector<asio::mutable_buffer>>;
  std::array<crecv, 3> rx{};
  for (std::size_t i = 0; i < rx.size(); ++i)
    rx[i].buffers = {asio::buffer(storage[i])};

  state send_st, recv_st;
  asio::async_recvmmsg(bv, rx, handler{&recv_st});
  asio::async_sendmmsg(av, tx, handler{&send_st});
  io.run();

  if (send_st.calls != 1 || send_st.ec || send_st.count != 3)
    return 1;
  if (recv_st.calls != 1 || recv_st.ec || recv_st.count != 3)
    return 2;
  if (tx[0].bytes_transferred != 2 || tx[1].bytes_transferred != 0 ||
      tx[2].bytes_transferred != 2)
    return 3;
  if (rx[0].bytes_transferred != 2 || rx[1].bytes_transferred != 0 ||
      rx[2].bytes_transferred != 2)
    return 4;
  if (std::string_view(storage[0].data(), 2) != "ab" ||
      std::string_view(storage[2].data(), 2) != "cd")
    return 5;

  return 0;
}

// G13 (FI01-R2A/R2B): using exports allow calls via asio::, asio::mmsg:: and ADL;
// four directions x four tail-argument forms, each with independent socket
// pairs, two distinct non-empty payloads, two-slot arrays with non-zero tail
// sentinels, and native peer verification. Wrong direction, bare socket and
// temporary vector remain compile-time rejected.
struct g13_outcome {
  int calls = 0;
  asio::error_code ec{};
  std::size_t n = 0;
  std::size_t head_bytes = 0;
  std::size_t tail_bytes = 0;
  int tail_flags = 0;
  udp::endpoint head_source{};
};

// Shared result validator: exactly one callback, success, expected count,
// head length written, tail sentinel untouched. Rejects n=2, tail written,
// and non-empty ec records.
inline bool g13_outcome_ok(const g13_outcome& o, std::size_t expected_n,
                           std::size_t head_len,
                           std::size_t tail_sentinel_bytes) {
  if (o.calls != 1 || o.ec)
    return false;
  if (o.n != expected_n)
    return false;
  if (o.head_bytes != head_len)
    return false;
  if (o.tail_bytes != tail_sentinel_bytes)
    return false;
  return true;
}

// FI01-R3A: per-packet pre-send result shared by the formal pre-send path and
// the self-check. Each send uses the ec overload, records its actual byte
// count and error, and is validated before the next packet is queued.
struct g13_presend_check {
  bool ok = false;
  const char* direction = "";
  const char* form_name = "";
  int packet = 0;
  const char* payload = nullptr;
  std::size_t payload_size = 0;
  std::size_t expected = 0;
  std::size_t actual = 0;
  asio::error_code ec{};
};

inline g13_presend_check g13_check_presend(const char* direction,
                                           const char* form_name, int packet,
                                           const asio::error_code& ec,
                                           std::size_t actual,
                                           std::size_t expected,
                                           const char* payload = nullptr,
                                           std::size_t payload_size = 0) noexcept {
  g13_presend_check r;
  r.direction = direction;
  r.form_name = form_name;
  r.packet = packet;
  r.payload = payload;
  r.payload_size = payload_size;
  r.expected = expected;
  r.actual = actual;
  r.ec = ec;
  r.ok = (!ec && actual == expected);
  return r;
}

// FI01-R4A: prints the formal pre-send record on success and failure alike.
// The payload is printed with the known compile-time array length, never with
// the returned byte count as the readable range. The self-check passes the
// independent direction label "selfcheck", so its lines never count as formal
// pre-sends. Returns the check verdict unchanged.
inline bool g13_presend_ok(const g13_presend_check& c) {
  if (c.payload != nullptr && c.payload_size > 0) {
    std::fprintf(stderr,
                 "G13 [%s %s] presend packet=%d payload=%.*s "
                 "expected_bytes=%zu actual_bytes=%zu ec=%s ok=%d\n",
                 c.direction, c.form_name, c.packet,
                 static_cast<int>(c.payload_size), c.payload, c.expected,
                 c.actual, mmsg_test::ec_text(c.ec).c_str(), c.ok ? 1 : 0);
  } else {
    std::fprintf(stderr,
                 "G13 [%s %s] presend packet=%d payload=- "
                 "expected_bytes=%zu actual_bytes=%zu ec=%s ok=%d\n",
                 c.direction, c.form_name, c.packet, c.expected, c.actual,
                 mmsg_test::ec_text(c.ec).c_str(), c.ok ? 1 : 0);
  }
  return c.ok;
}

// Native peer recheck result for the send directions. `first_attempted` and
// `second_attempted` record whether each native read actually ran; an
// unexecuted read is never compared against an initialized error value.
struct g13_peer_check {
  bool first_attempted = false;
  asio::error_code first_ec{};
  std::size_t first_len = 0;
  std::array<char, 8> first_buf{};
  bool second_attempted = false;
  asio::error_code second_ec{};
  std::size_t second_len = 0;
  std::array<char, 8> second_buf{};
  asio::error_code third_ec{};
};

inline bool g13_peer_ok(const g13_peer_check& p, bool expect_two) {
  if (!p.first_attempted || p.first_ec || p.first_len != 2)
    return false;
  if (std::string_view(p.first_buf.data(), 2) != "a1")
    return false;
  if (!p.second_attempted)
    return false;
  if (expect_two) {
    return !p.second_ec && p.second_len == 2 &&
           std::string_view(p.second_buf.data(), 2) == "b2";
  }
  return p.second_ec == asio::error::would_block;
}

// FI01-R3B: native recheck record for the receive directions. `attempted`
// distinguishes "not re-read" (unconditional receive already consumed both
// slots) from "re-read failed".
struct g13_second_probe {
  bool attempted = false;
  asio::error_code ec{};
  std::size_t len = 0;
  std::array<char, 8> buf{};
  bool source_ok = false;
};

// Unconditional receive must not re-read (both slots already hold a1/b2 and
// content is checked separately). Conditional receive must really read b2;
// recv_from also verifies the source endpoint.
inline bool g13_recv_second_ok(const g13_second_probe& p, bool eager,
                               bool expect_source) {
  if (eager)
    return !p.attempted;
  if (!p.attempted)
    return false;
  if (p.ec || p.len != 2)
    return false;
  if (p.buf[0] != 'b' || p.buf[1] != '2')
    return false;
  if (expect_source && !p.source_ok)
    return false;
  return true;
}

inline std::string g13_second_text(const g13_second_probe& p) {
  if (!p.attempted)
    return "NOT-RUN";
  char text[96];
  std::snprintf(text, sizeof text, "(%s,%zu,%.2s)",
                mmsg_test::ec_text(p.ec).c_str(), p.len, p.buf.data());
  return text;
}

inline std::string g13_peer_first_text(const g13_peer_check& p) {
  if (!p.first_attempted)
    return "NOT-RUN";
  char text[96];
  std::snprintf(text, sizeof text, "(%s,%zu,%.2s)",
                mmsg_test::ec_text(p.first_ec).c_str(), p.first_len,
                p.first_buf.data());
  return text;
}

inline std::string g13_peer_second_text(const g13_peer_check& p) {
  if (!p.second_attempted)
    return "NOT-RUN";
  char text[96];
  std::snprintf(text, sizeof text, "(%s,%zu,%.2s)",
                mmsg_test::ec_text(p.second_ec).c_str(), p.second_len,
                p.second_buf.data());
  return text;
}

template <class RecvDesc, class SendDesc>
bool g13_run_send_to(const char* form_name, int form, int& rc) {
  asio::io_context io;
  const udp::endpoint loopback(asio::ip::address_v4::loopback(), 0);
  socket_t sender(io, loopback);
  socket_t receiver(io, loopback);
  udp_mmsg_view sv(sender);
  const std::array<char, 2> p1{'a', '1'};
  const std::array<char, 2> p2{'b', '2'};
  std::array<SendDesc, 2> tx{};
  tx[0].buffers = asio::buffer(p1);
  tx[0].destination = receiver.local_endpoint();
  tx[1].buffers = asio::buffer(p2);
  tx[1].destination = receiver.local_endpoint();
  tx[1].bytes_transferred = 999; // tail sentinel
  state st;
  switch (form) {
    case 0: {
      auto op = asio::async_sendmmsg_to(sv, tx, 0, asio::transfer_exactly(1));
      std::move(op)(handler{&st});
      io.run();
      break;
    }
    case 1: {
      auto op = asio::async_sendmmsg_to(sv, tx, asio::transfer_exactly(1));
      std::move(op)(handler{&st});
      io.run();
      break;
    }
    case 2: {
      asio::async_sendmmsg_to(sv, tx, 0, handler{&st});
      io.run();
      break;
    }
    case 3: {
      asio::async_sendmmsg_to(sv, tx, 0, asio::transfer_exactly(1),
                               asio::deferred)(handler{&st});
      io.run();
      break;
    }
  }
  const bool eager = (form == 2);
  const std::size_t expected_n = eager ? 2 : 1;
  const std::size_t tail_expected = eager ? 2 : 999;
  g13_outcome out;
  out.calls = st.calls;
  out.ec = st.ec;
  out.n = st.count;
  out.head_bytes = tx[0].bytes_transferred;
  out.tail_bytes = tx[1].bytes_transferred;
  out.tail_flags = 0;
  g13_peer_check peer;
  receiver.non_blocking(true);
  udp::endpoint from;
  peer.first_attempted = true;
  peer.first_len = receiver.receive_from(asio::buffer(peer.first_buf), from,
                                        0, peer.first_ec);
  if (!peer.first_ec) {
    peer.second_attempted = true;
    peer.second_len = receiver.receive_from(asio::buffer(peer.second_buf),
                                           from, 0, peer.second_ec);
  }
  const bool ok = g13_outcome_ok(out, expected_n, 2, tail_expected) &&
                  g13_peer_ok(peer, eager);
  std::fprintf(stderr,
               "G13 [send_to %s] calls=%d ec=%s n=%zu head_bytes=%zu "
               "tail_bytes=%zu tail_flags=%d peer=(first=%s second=%s) ok=%d\n",
               form_name, out.calls, mmsg_test::ec_text(out.ec).c_str(),
               out.n, out.head_bytes, out.tail_bytes, out.tail_flags,
               g13_peer_first_text(peer).c_str(),
               g13_peer_second_text(peer).c_str(), ok ? 1 : 0);
  rc = ok ? 0 : 1;
  return ok;
}

template <class RecvDesc, class SendDesc>
bool g13_run_send(const char* form_name, int form, int& rc) {
  asio::io_context io;
  const udp::endpoint loopback(asio::ip::address_v4::loopback(), 0);
  socket_t a(io, loopback);
  socket_t b(io, loopback);
  a.connect(b.local_endpoint());
  b.connect(a.local_endpoint());
  udp_mmsg_view av(a);
  udp_mmsg_view bv(b);
  const std::array<char, 2> p1{'a', '1'};
  const std::array<char, 2> p2{'b', '2'};
  std::array<SendDesc, 2> tx{};
  tx[0].buffers = asio::buffer(p1);
  tx[1].buffers = asio::buffer(p2);
  tx[1].bytes_transferred = 999;
  state st;
  switch (form) {
    case 0: {
      auto op = asio::async_sendmmsg(av, tx, 0, asio::transfer_exactly(1));
      std::move(op)(handler{&st});
      io.run();
      break;
    }
    case 1: {
      auto op = asio::async_sendmmsg(av, tx, asio::transfer_exactly(1));
      std::move(op)(handler{&st});
      io.run();
      break;
    }
    case 2: {
      asio::async_sendmmsg(av, tx, 0, handler{&st});
      io.run();
      break;
    }
    case 3: {
      asio::async_sendmmsg(av, tx, 0, asio::transfer_exactly(1),
                           asio::deferred)(handler{&st});
      io.run();
      break;
    }
  }
  const bool eager = (form == 2);
  const std::size_t expected_n = eager ? 2 : 1;
  const std::size_t tail_expected = eager ? 2 : 999;
  g13_outcome out;
  out.calls = st.calls;
  out.ec = st.ec;
  out.n = st.count;
  out.head_bytes = tx[0].bytes_transferred;
  out.tail_bytes = tx[1].bytes_transferred;
  g13_peer_check peer;
  b.non_blocking(true);
  udp::endpoint from;
  peer.first_attempted = true;
  peer.first_len =
      b.receive_from(asio::buffer(peer.first_buf), from, 0, peer.first_ec);
  if (!peer.first_ec) {
    peer.second_attempted = true;
    peer.second_len = b.receive_from(asio::buffer(peer.second_buf), from, 0,
                                     peer.second_ec);
  }
  const bool ok = g13_outcome_ok(out, expected_n, 2, tail_expected) &&
                  g13_peer_ok(peer, eager);
  std::fprintf(stderr,
               "G13 [send %s] calls=%d ec=%s n=%zu head_bytes=%zu "
               "tail_bytes=%zu tail_flags=%d peer=(first=%s second=%s) ok=%d\n",
               form_name, out.calls, mmsg_test::ec_text(out.ec).c_str(),
               out.n, out.head_bytes, out.tail_bytes, out.tail_flags,
               g13_peer_first_text(peer).c_str(),
               g13_peer_second_text(peer).c_str(), ok ? 1 : 0);
  (void)bv;
  rc = ok ? 0 : 1;
  return ok;
}

template <class RecvDesc, class SendDesc>
bool g13_run_recv_from(const char* form_name, int form, int& rc) {
  asio::io_context io;
  const udp::endpoint loopback(asio::ip::address_v4::loopback(), 0);
  socket_t sender(io, loopback);
  socket_t receiver(io, loopback);
  udp_mmsg_view rv(receiver);
  const std::array<char, 2> p1{'a', '1'};
  const std::array<char, 2> p2{'b', '2'};
  // FI01-R3A: each pre-send is validated by the shared helper before the next
  // packet is queued; a failed pre-send never falls through to a combinational
  // read or a timeout.
  {
    asio::error_code ec1;
    const std::size_t n1 =
        sender.send_to(asio::buffer(p1), receiver.local_endpoint(), 0, ec1);
    if (!g13_presend_ok(g13_check_presend("recv_from", form_name, 1, ec1, n1,
                                          p1.size(), p1.data(),
                                          p1.size()))) {
      rc = 1;
      return false;
    }
    asio::error_code ec2;
    const std::size_t n2 =
        sender.send_to(asio::buffer(p2), receiver.local_endpoint(), 0, ec2);
    if (!g13_presend_ok(g13_check_presend("recv_from", form_name, 2, ec2, n2,
                                          p2.size(), p2.data(),
                                          p2.size()))) {
      rc = 1;
      return false;
    }
  }
  std::array<char, 8> s0{};
  std::array<char, 8> s1{};
  std::array<RecvDesc, 2> rx{};
  rx[0].buffers = asio::buffer(s0);
  rx[1].buffers = asio::buffer(s1);
  rx[1].bytes_transferred = 777;
  rx[1].flags = 55;
  rx[1].source = udp::endpoint(asio::ip::address_v4::loopback(), 7777);
  const auto tail_source = rx[1].source;
  state st;
  switch (form) {
    case 0: {
      auto op = asio::async_recvmmsg_from(rv, rx, 0, asio::transfer_exactly(1));
      std::move(op)(handler{&st});
      io.run();
      break;
    }
    case 1: {
      auto op = asio::async_recvmmsg_from(rv, rx, asio::transfer_exactly(1));
      std::move(op)(handler{&st});
      io.run();
      break;
    }
    case 2: {
      asio::async_recvmmsg_from(rv, rx, 0, handler{&st});
      io.run();
      break;
    }
    case 3: {
      asio::async_recvmmsg_from(rv, rx, 0, asio::transfer_exactly(1),
                                asio::deferred)(handler{&st});
      io.run();
      break;
    }
  }
  const bool eager = (form == 2);
  const std::size_t expected_n = eager ? 2 : 1;
  g13_outcome out;
  out.calls = st.calls;
  out.ec = st.ec;
  out.n = st.count;
  out.head_bytes = rx[0].bytes_transferred;
  out.tail_bytes = rx[1].bytes_transferred;
  out.tail_flags = static_cast<int>(rx[1].flags);
  // Native recheck of the second packet when only one was composed-received.
  g13_second_probe probe;
  bool content_ok = false;
  if (eager) {
    content_ok = (rx[0].bytes_transferred == 2 && s0[0] == 'a' && s0[1] == '1' &&
                  rx[1].bytes_transferred == 2 && s1[0] == 'b' && s1[1] == '2');
  } else {
    content_ok = (rx[0].bytes_transferred == 2 && s0[0] == 'a' && s0[1] == '1' &&
                  rx[1].bytes_transferred == 777 && rx[1].flags == 55 &&
                  rx[1].source == tail_source);
    receiver.non_blocking(true);
    udp::endpoint probe_from;
    probe.attempted = true;
    probe.len = receiver.receive_from(asio::buffer(probe.buf), probe_from, 0,
                                     probe.ec);
    probe.source_ok = (probe_from == sender.local_endpoint());
  }
  const bool ok =
      g13_outcome_ok(out, expected_n, 2, eager ? 2 : 777) && content_ok &&
      g13_recv_second_ok(probe, eager, true);
  std::fprintf(stderr,
               "G13 [recv_from %s] calls=%d ec=%s n=%zu head_bytes=%zu "
               "tail_bytes=%zu tail_flags=%d second=%s ok=%d\n",
               form_name, out.calls, mmsg_test::ec_text(out.ec).c_str(),
               out.n, out.head_bytes, out.tail_bytes, out.tail_flags,
               g13_second_text(probe).c_str(), ok ? 1 : 0);
  rc = ok ? 0 : 1;
  return ok;
}

template <class RecvDesc, class SendDesc>
bool g13_run_recv(const char* form_name, int form, int& rc) {
  asio::io_context io;
  const udp::endpoint loopback(asio::ip::address_v4::loopback(), 0);
  socket_t a(io, loopback);
  socket_t b(io, loopback);
  a.connect(b.local_endpoint());
  b.connect(a.local_endpoint());
  udp_mmsg_view av(a);
  const std::array<char, 2> p1{'a', '1'};
  const std::array<char, 2> p2{'b', '2'};
  // FI01-R3A: each pre-send uses the ec overload, keeps its own byte count and
  // error, and is validated by the shared helper before the next packet.
  {
    asio::error_code ec1;
    const std::size_t n1 = b.send(asio::buffer(p1), 0, ec1);
    if (!g13_presend_ok(g13_check_presend("recv", form_name, 1, ec1, n1,
                                          p1.size(), p1.data(),
                                          p1.size()))) {
      rc = 1;
      return false;
    }
    asio::error_code ec2;
    const std::size_t n2 = b.send(asio::buffer(p2), 0, ec2);
    if (!g13_presend_ok(g13_check_presend("recv", form_name, 2, ec2, n2,
                                          p2.size(), p2.data(),
                                          p2.size()))) {
      rc = 1;
      return false;
    }
  }
  std::array<char, 8> s0{};
  std::array<char, 8> s1{};
  std::array<RecvDesc, 2> rx{};
  rx[0].buffers = asio::buffer(s0);
  rx[1].buffers = asio::buffer(s1);
  rx[1].bytes_transferred = 777;
  rx[1].flags = 55;
  state st;
  switch (form) {
    case 0: {
      auto op = asio::async_recvmmsg(av, rx, 0, asio::transfer_exactly(1));
      std::move(op)(handler{&st});
      io.run();
      break;
    }
    case 1: {
      auto op = asio::async_recvmmsg(av, rx, asio::transfer_exactly(1));
      std::move(op)(handler{&st});
      io.run();
      break;
    }
    case 2: {
      asio::async_recvmmsg(av, rx, 0, handler{&st});
      io.run();
      break;
    }
    case 3: {
      asio::async_recvmmsg(av, rx, 0, asio::transfer_exactly(1),
                           asio::deferred)(handler{&st});
      io.run();
      break;
    }
  }
  const bool eager = (form == 2);
  const std::size_t expected_n = eager ? 2 : 1;
  g13_outcome out;
  out.calls = st.calls;
  out.ec = st.ec;
  out.n = st.count;
  out.head_bytes = rx[0].bytes_transferred;
  out.tail_bytes = rx[1].bytes_transferred;
  out.tail_flags = static_cast<int>(rx[1].flags);
  g13_second_probe probe;
  bool content_ok = false;
  if (eager) {
    content_ok = (rx[0].bytes_transferred == 2 && s0[0] == 'a' && s0[1] == '1' &&
                  rx[1].bytes_transferred == 2 && s1[0] == 'b' && s1[1] == '2');
  } else {
    content_ok = (rx[0].bytes_transferred == 2 && s0[0] == 'a' && s0[1] == '1' &&
                  rx[1].bytes_transferred == 777 && rx[1].flags == 55);
    // Native recheck: connected socket a reads the second queued datagram.
    a.non_blocking(true);
    probe.attempted = true;
    probe.len = a.receive(asio::buffer(probe.buf), 0, probe.ec);
  }
  const bool ok =
      g13_outcome_ok(out, expected_n, 2, eager ? 2 : 777) && content_ok &&
      g13_recv_second_ok(probe, eager, false);
  std::fprintf(stderr,
               "G13 [recv %s] calls=%d ec=%s n=%zu head_bytes=%zu "
               "tail_bytes=%zu tail_flags=%d second=%s ok=%d\n",
               form_name, out.calls, mmsg_test::ec_text(out.ec).c_str(),
               out.n, out.head_bytes, out.tail_bytes, out.tail_flags,
               g13_second_text(probe).c_str(), ok ? 1 : 0);
  rc = ok ? 0 : 1;
  return ok;
}

int run_g13() {
  // ---- validator self-checks: same g13_outcome_ok must reject bad records ----
  {
    g13_outcome good;
    good.calls = 1;
    good.n = 1;
    good.head_bytes = 2;
    good.tail_bytes = 999;
    if (!g13_outcome_ok(good, 1, 2, 999)) {
      std::fprintf(stderr, "G13 [selfcheck] valid record rejected\n");
      return 90;
    }
    g13_outcome n_two = good;
    n_two.n = 2;
    if (g13_outcome_ok(n_two, 1, 2, 999)) {
      std::fprintf(stderr,
                   "G13 [selfcheck] n=2 accepted for expected 1 (expected "
                   "reject)\n");
      return 91;
    }
    g13_outcome tail_written = good;
    tail_written.tail_bytes = 2;
    if (g13_outcome_ok(tail_written, 1, 2, 999)) {
      std::fprintf(stderr,
                   "G13 [selfcheck] tail-written record accepted (expected "
                   "reject)\n");
      return 92;
    }
    g13_outcome bad_ec = good;
    bad_ec.ec = asio::error::connection_refused;
    if (g13_outcome_ok(bad_ec, 1, 2, 999)) {
      std::fprintf(stderr,
                   "G13 [selfcheck] error record accepted (expected reject)\n");
      return 93;
    }
    g13_peer_check good_peer;
    good_peer.first_attempted = true;
    good_peer.first_len = 2;
    good_peer.first_buf = {'a', '1'};
    good_peer.second_attempted = true;
    good_peer.second_ec = asio::error::would_block;
    if (!g13_peer_ok(good_peer, false) || g13_peer_ok(good_peer, true)) {
      std::fprintf(stderr, "G13 [selfcheck] peer validator mismatch\n");
      return 94;
    }
    // FI01-R3A: the same pre-send check feeds first-packet error, second-packet
    // short send and normal two packets; the first two must point at packet 1
    // and 2 respectively and fail.
    {
      int pass = 0;
      int total = 0;
      auto expect_presend = [&](const char* sample, int packet,
                                const asio::error_code& ec, std::size_t actual,
                                bool expect_ok) {
        ++total;
        const g13_presend_check c = g13_check_presend(
            "selfcheck", sample, packet, ec, actual, 2);
        const bool ok = g13_presend_ok(c);
        const bool match = (ok == expect_ok) && (c.packet == packet) &&
                           (c.expected == 2) && (c.actual == actual);
        std::fprintf(stderr,
                     "G13 [presend-selfcheck] sample=%s packet=%d expected=%s "
                     "actual=%s ec=%s result=%s\n",
                     sample, c.packet, expect_ok ? "accept" : "reject",
                     ok ? "accept" : "reject",
                     mmsg_test::ec_text(c.ec).c_str(),
                     match ? "match" : "MISMATCH");
        if (match)
          ++pass;
        return match;
      };
      if (!expect_presend("first-packet-error", 1, asio::error::connection_refused, 2, false) ||
          !expect_presend("second-packet-short", 2, asio::error_code(), 1, false) ||
          !expect_presend("both-normal", 1, asio::error_code(), 2, true) ||
          !expect_presend("both-normal", 2, asio::error_code(), 2, true)) {
        std::fprintf(stderr, "G13 [presend-selfcheck] summary: %d/%d matched\n",
                     pass, total);
        return 95;
      }
      std::fprintf(stderr, "G13 [presend-selfcheck] summary: %d/%d matched\n",
                   pass, total);
    }
    // FI01-R3B: the same second-read verdict must reject "needs read but not
    // read", "read returned invalid_argument" and "second packet wrong", and
    // accept the unconditional receive that did not re-read.
    {
      g13_second_probe unread;
      if (!g13_recv_second_ok(unread, true, true) ||
          !g13_recv_second_ok(unread, true, false)) {
        std::fprintf(stderr,
                     "G13 [second-selfcheck] unconditional unread rejected\n");
        return 96;
      }
      if (g13_recv_second_ok(unread, false, true) ||
          g13_recv_second_ok(unread, false, false)) {
        std::fprintf(stderr,
                     "G13 [second-selfcheck] conditional unread accepted\n");
        return 97;
      }
      g13_second_probe inv;
      inv.attempted = true;
      inv.ec = asio::error::invalid_argument;
      inv.len = 0;
      if (g13_recv_second_ok(inv, false, false)) {
        std::fprintf(stderr,
                     "G13 [second-selfcheck] invalid_argument accepted\n");
        return 98;
      }
      g13_second_probe wrong;
      wrong.attempted = true;
      wrong.len = 2;
      wrong.buf = {'x', 'y'};
      if (g13_recv_second_ok(wrong, false, false)) {
        std::fprintf(stderr,
                     "G13 [second-selfcheck] wrong second packet accepted\n");
        return 99;
      }
      g13_second_probe valid_second;
      valid_second.attempted = true;
      valid_second.len = 2;
      valid_second.buf = {'b', '2'};
      valid_second.source_ok = true;
      if (!g13_recv_second_ok(valid_second, false, true) ||
          !g13_recv_second_ok(valid_second, false, false)) {
        std::fprintf(stderr,
                     "G13 [second-selfcheck] valid second packet rejected\n");
        return 100;
      }
      g13_second_probe bad_src = valid_second;
      bad_src.source_ok = false;
      if (g13_recv_second_ok(bad_src, false, true)) {
        std::fprintf(stderr,
                     "G13 [second-selfcheck] bad source accepted in recv_from\n");
        return 101;
      }
      std::fprintf(stderr,
                   "G13 [second-selfcheck] unconditional-unread=accept "
                   "conditional-unread=reject invalid-argument=reject "
                   "wrong-second=reject bad-source=reject valid=accept\n");
    }
  }

  // ---- sync qualified names: asio::, asio::mmsg:: and ADL ----
  {
    asio::io_context io;
    const udp::endpoint loopback(asio::ip::address_v4::loopback(), 0);
    socket_t sender(io, loopback);
    socket_t receiver(io, loopback);
    std::array<char, 2> payload{'a', 'd'};
    std::array<send_desc, 1> tx{};
    tx[0].buffers = asio::buffer(payload);
    tx[0].destination = receiver.local_endpoint();
    std::array<char, 4> storage{};
    std::array<recv_desc, 1> rx{};
    rx[0].buffers = asio::buffer(storage);
    asio::error_code ec;
    udp_mmsg_view sv(sender);
    udp_mmsg_view rv(receiver);
    if (asio::sendmmsg_to(sv, tx, ec) != 1 || ec)
      return 1;
    if (asio::recvmmsg_from(rv, rx, ec) != 1 || ec)
      return 2;
    if (asio::mmsg::sendmmsg_to(sv, tx, ec) != 1 || ec)
      return 3;
    if (asio::mmsg::recvmmsg_from(rv, rx, ec) != 1 || ec)
      return 4;
    if (sendmmsg_to(sv, tx, ec) != 1 || ec)
      return 5;
    if (recvmmsg_from(rv, rx, ec) != 1 || ec)
      return 6;
  }

  // ---- four directions x four forms ----
  static constexpr const char* form_names[4] = {
      "(0,cond)", "(cond)", "(0,callback)", "(0,cond,deferred)"};
  int rc = 0;
  for (int form = 0; form < 4; ++form) {
    if (!g13_run_send_to<recv_desc, send_desc>(form_names[form], form, rc))
      return 20 + form;
    if (!g13_run_send<conn_recv, conn_send>(form_names[form], form, rc))
      return 30 + form;
    if (!g13_run_recv_from<recv_desc, send_desc>(form_names[form], form, rc))
      return 40 + form;
    if (!g13_run_recv<conn_recv, conn_send>(form_names[form], form, rc))
      return 50 + form;
  }

  return 0;
}

// Compile-time negatives (in a template context so substitution failure is
// SFINAE rather than a hard error): wrong direction, bare socket, temporary
// owning vector.
template <class V, class R>
concept can_async_send_to = requires(V& v, R&& r) {
  asio::async_sendmmsg_to(v, std::forward<R>(r), 0, asio::transfer_exactly(1));
};
template <class V, class R>
concept can_sync_send_to = requires(V& v, R&& r, asio::error_code& ec) {
  asio::sendmmsg_to(v, std::forward<R>(r), ec);
};
static_assert(!can_async_send_to<udp_mmsg_view, std::array<recv_desc, 1>&>);
static_assert(!can_sync_send_to<socket_t, std::array<send_desc, 1>&>);
static_assert(!can_async_send_to<udp_mmsg_view, std::vector<send_desc>>);
static_assert(can_async_send_to<udp_mmsg_view, std::array<send_desc, 1>&>);
static_assert(can_sync_send_to<udp_mmsg_view, std::array<send_desc, 1>&>);

} // namespace

int main(int argc, char** argv) {
  if (argc != 2)
    return 2;
  const std::string_view id(argv[1]);
  if (id == "G01")
    return run_g01();
  if (id == "G02")
    return run_g02();
  if (id == "G03")
    return run_g03();
  if (id == "G04")
    return run_g04();
  if (id == "G05")
    return run_g05();
  if (id == "G06")
    return run_g06();
  if (id == "G07")
    return run_g07();
  if (id == "G08")
    return run_g08();
  if (id == "G09")
    return run_g09();
  if (id == "G10")
    return run_g10();
  if (id == "G11")
    return run_g11();
  if (id == "G12")
    return run_g12();
  if (id == "G13")
    return run_g13();
  return 1;
}
