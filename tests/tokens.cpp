#include <mmsg/mmsg.hpp>
#include "support.hpp"

#include <asio/any_io_executor.hpp>
#include <asio/as_tuple.hpp>
#include <asio/bind_allocator.hpp>
#include <asio/bind_cancellation_slot.hpp>
#include <asio/bind_executor.hpp>
#include <asio/bind_immediate_executor.hpp>
#include <asio/buffer.hpp>
#include <asio/cancel_after.hpp>
#include <asio/co_spawn.hpp>
#include <asio/deferred.hpp>
#include <asio/experimental/awaitable_operators.hpp>
#include <asio/io_context.hpp>
#include <asio/ip/udp.hpp>
#include <asio/redirect_error.hpp>
#include <asio/strand.hpp>
#include <asio/steady_timer.hpp>
#include <asio/use_awaitable.hpp>
#include <asio/use_future.hpp>
#include <array>
#include <chrono>
#include <cstddef>
#include <cstdio>
#include <exception>
#include <memory>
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
using conn_send_desc = asio::mmsg::send_message<>;
using conn_recv_desc = asio::mmsg::recv_message<>;

using namespace std::chrono_literals;

// Runs an awaitable on io: drives the context, records the completion count,
// then rethrows any exception. A completion count other than 1 is reported as
// false so callers cannot silently pass a never-resumed coroutine.
template <class Awaitable>
bool run_case(asio::io_context& io, Awaitable&& aw, int* completions = nullptr) {
  std::exception_ptr eptr;
  int done = 0;
  asio::co_spawn(
      io,
      std::forward<Awaitable>(aw),
      [&](std::exception_ptr e) {
        eptr = e;
        ++done;
      });
  io.restart();
  io.run();
  if (completions)
    *completions = done;
  if (eptr)
    std::rethrow_exception(eptr);
  return done == 1;
}

// Named coroutine for the T03 success chain: sends "awt" and receives it back.
// Arguments are taken by value or reference to objects owned by the caller's
// frame, which outlives the io.run() that resumes this coroutine.
asio::awaitable<void> t03_success_chain(udp_mmsg_view send_view,
                                        udp_mmsg_view recv_view,
                                        udp::endpoint destination,
                                        std::array<char, 8>* storage,
                                        std::array<recv_desc, 1>* rx,
                                        int* completed) {
  const std::array<char, 3> payload{'a', 'w', 't'};
  std::array<send_desc, 1> tx{};
  tx[0].buffers = asio::buffer(payload);
  tx[0].destination = destination;
  std::size_t sent =
      co_await send_view.async_sendmmsg_to_some(tx, asio::use_awaitable);
  if (sent != 1)
    throw std::runtime_error("t03: send did not complete with 1");
  std::size_t received =
      co_await recv_view.async_recvmmsg_from_some(*rx, asio::use_awaitable);
  if (received != 1)
    throw std::runtime_error("t03: receive did not complete with 1");
  (void)storage;
  if (completed)
    ++*completed;
}

// Named coroutine for the T03 invalid-flags path: flags=1 must throw
// system_error(invalid_argument) at the co_await.
asio::awaitable<void> t03_invalid_flags(udp_mmsg_view send_view,
                                        udp::endpoint destination) {
  std::array<char, 1> b{'x'};
  std::array<send_desc, 1> tx{};
  tx[0].buffers = asio::buffer(b);
  tx[0].destination = destination;
  co_await send_view.async_sendmmsg_to_some(tx, 1, asio::use_awaitable);
}

// Named coroutine for the T03 control: legal flags=0 must complete normally
// and not be mistaken for the invalid-flags exception path.
asio::awaitable<void> t03_legal_flags(udp_mmsg_view send_view,
                                      udp::endpoint destination) {
  std::array<char, 1> b{'y'};
  std::array<send_desc, 1> tx{};
  tx[0].buffers = asio::buffer(b);
  tx[0].destination = destination;
  std::size_t n =
      co_await send_view.async_sendmmsg_to_some(tx, 0, asio::use_awaitable);
  if (n != 1)
    throw std::runtime_error("t03 control: expected 1");
}

// Compile-time negative: a temporary owning vector is not a valid message
// range for the composed async entry point (requires message_range, which
// rejects non-borrowed ranges).
template <class V>
concept can_async_recv_temp_vector = requires(V& v) {
  v.async_recvmmsg_from_some(std::vector<recv_desc>{});
};
static_assert(!can_async_recv_temp_vector<udp_mmsg_view>);

// T01: default token, the operation is created from a temporary view while a
// non-empty packet is already queued. Before starting: the queue is still
// readable and the descriptor sentinel is untouched. After starting: one
// completion, ({}, 1), payload written back.
int run_t01() {
  asio::io_context io;
  const udp::endpoint loopback(asio::ip::address_v4::loopback(), 0);
  socket_t sender(io, loopback);
  socket_t receiver(io, loopback);

  // Queue one identifiable non-empty packet before creating the operation.
  const std::array<char, 3> payload{'l', 'a', 'z'};
  sender.send_to(asio::buffer(payload), receiver.local_endpoint());

  std::array<char, 8> storage{};
  std::array<recv_desc, 1> rx{};
  rx[0].buffers = asio::buffer(storage);
  rx[0].bytes_transferred = 999;
  rx[0].flags = 55;
  rx[0].source = udp::endpoint(asio::ip::address_v4::loopback(), 9999);
  const auto sentinel_source = rx[0].source;

  // Confirm the queue is readable (non-zero) before creating the operation.
  {
    asio::error_code avail_ec;
    std::size_t avail = receiver.available(avail_ec);
    if (avail_ec || avail == 0)
      return 10;
  }

  auto op = udp_mmsg_view(receiver).async_recvmmsg_from_some(rx);

  // Before starting: the queue is still readable and the sentinel is intact.
  {
    asio::error_code avail_ec;
    std::size_t avail = receiver.available(avail_ec);
    if (avail_ec || avail == 0)
      return 11; // packet was consumed before start
    if (rx[0].bytes_transferred != 999 || rx[0].flags != 55 ||
        rx[0].source != sentinel_source)
      return 12;
  }

  // Explicit start: one completion with ({}, 1) and the payload written back.
  int calls = 0;
  asio::error_code out_ec;
  std::size_t out_n = 0;
  std::move(op)([&](asio::error_code ec, std::size_t n) {
    ++calls;
    out_ec = ec;
    out_n = n;
  });
  io.run();
  if (calls != 1 || out_ec || out_n != 1)
    return 1;
  if (rx[0].bytes_transferred != 3 ||
      std::string_view(storage.data(), 3) != "laz")
    return 2;

  // After completion the datagram is gone: non-blocking native read reports
  // would_block.
  receiver.non_blocking(true);
  {
    std::array<char, 8> probe_buf{};
    udp::endpoint from;
    asio::error_code ec;
    receiver.receive_from(asio::buffer(probe_buf), from, 0, ec);
    if (ec != asio::error::would_block)
      return 13;
  }
  receiver.non_blocking(false);

  return 0;
}

// T02: explicit deferred, a destroyed unstarted operation neither consumes the
// queued packet nor writes results; a living lvalue vector and a temporary
// span start successfully.
int run_t02() {
  asio::io_context io;
  const udp::endpoint loopback(asio::ip::address_v4::loopback(), 0);
  socket_t sender(io, loopback);
  socket_t receiver(io, loopback);
  udp_mmsg_view view(receiver);

  // ---- 1. Unstarted deferred: queue a packet, create the op, destroy it
  //         without starting. The packet must still be there. ----
  {
    const std::array<char, 2> payload{'u', '1'};
    sender.send_to(asio::buffer(payload), receiver.local_endpoint());

    std::vector<char> storage(8, 0);
    std::vector<recv_desc> rx(1);
    rx[0].buffers = asio::buffer(storage);
    rx[0].bytes_transferred = 888;
    {
      auto op = view.async_recvmmsg_from_some(rx, asio::deferred);
      (void)op; // destroyed without starting
    }
    // The descriptor sentinel is untouched.
    if (rx[0].bytes_transferred != 888)
      return 10;
    // The packet is still queued: native non-blocking receive gets it.
    receiver.non_blocking(true);
    std::array<char, 8> probe_buf{};
    udp::endpoint from;
    asio::error_code ec;
    auto got = receiver.receive_from(asio::buffer(probe_buf), from, 0, ec);
    if (ec || got != 2 || probe_buf[0] != 'u' || probe_buf[1] != '1')
      return 1;
    receiver.non_blocking(false);
  }

  // ---- 2. Living lvalue vector starts successfully (queue a fresh packet). ----
  {
    io.restart();
    const std::array<char, 2> payload{'v', '1'};
    sender.send_to(asio::buffer(payload), receiver.local_endpoint());

    std::vector<char> storage(8, 0);
    std::vector<recv_desc> rx(1);
    rx[0].buffers = asio::buffer(storage);
    auto op = view.async_recvmmsg_from_some(rx, asio::deferred);
    int calls = 0;
    asio::error_code out_ec;
    std::size_t out_n = 0;
    std::move(op)([&](asio::error_code ec, std::size_t n) {
      ++calls;
      out_ec = ec;
      out_n = n;
    });
    io.run();
    if (calls != 1 || out_ec || out_n != 1)
      return 2;
    if (rx[0].bytes_transferred != 2 || storage[0] != 'v' || storage[1] != '1')
      return 3;
  }

  // ---- 3. Temporary span starts successfully. ----
  {
    io.restart();
    const std::array<char, 2> payload{'v', '2'};
    sender.send_to(asio::buffer(payload), receiver.local_endpoint());

    std::array<char, 8> storage{};
    std::array<recv_desc, 1> rx{};
    rx[0].buffers = asio::buffer(storage);
    auto op = view.async_recvmmsg_from_some(
        std::span<recv_desc>(rx.data(), rx.size()), asio::deferred);
    int calls = 0;
    asio::error_code out_ec;
    std::size_t out_n = 0;
    std::move(op)([&](asio::error_code ec, std::size_t n) {
      ++calls;
      out_ec = ec;
      out_n = n;
    });
    io.run();
    if (calls != 1 || out_ec || out_n != 1)
      return 4;
    if (rx[0].bytes_transferred != 2 || storage[0] != 'v' || storage[1] != '2')
      return 5;
  }

  return 0;
}

// T03: use_awaitable, co_await returns N; invalid flags throw system_error
// with the exact code; one read/write chain resumes once.
int run_t03() {
  asio::io_context io;
  const udp::endpoint loopback(asio::ip::address_v4::loopback(), 0);
  socket_t sender(io, loopback);
  socket_t receiver(io, loopback);
  udp_mmsg_view send_view(sender);
  udp_mmsg_view recv_view(receiver);

  std::array<char, 8> storage{};
  std::array<recv_desc, 1> rx{};
  rx[0].buffers = asio::buffer(storage);

  // Success chain: named coroutine, completion counted inside the frame.
  {
    int completions = 0;
    int inner_completed = 0;
    bool ok = run_case(io,
                       t03_success_chain(send_view, recv_view,
                                         receiver.local_endpoint(), &storage,
                                         &rx, &inner_completed),
                       &completions);
    if (!ok || completions != 1 || inner_completed != 1)
      return 1;
    if (rx[0].bytes_transferred != 3 ||
        std::string_view(storage.data(), 3) != "awt")
      return 2;
  }

  // Invalid flags throw system_error with invalid_argument. The named
  // coroutine takes only values; the handler records the exception and the
  // completion count, and run_case rethrows after recording.
  {
    io.restart();
    int completions = 0;
    bool ok = false;
    bool correct_error = false;
    try {
      ok = run_case(io,
                    t03_invalid_flags(send_view, receiver.local_endpoint()),
                    &completions);
    } catch (const asio::system_error& e) {
      correct_error = (e.code() == asio::error::invalid_argument);
    } catch (...) {
      return 4; // unexpected exception type
    }
    if (ok || completions != 1)
      return 5; // must have completed exactly once and thrown
    if (!correct_error)
      return 3; // wrong error code or no exception
  }

  // Control: a legal flags=0 send must not be reported as the expected
  // exception (the named coroutine completes normally).
  {
    io.restart();
    int completions = 0;
    bool threw = false;
    try {
      bool ok = run_case(io,
                         t03_legal_flags(send_view, receiver.local_endpoint()),
                         &completions);
      if (!ok || completions != 1)
        return 6;
    } catch (...) {
      threw = true;
    }
    if (threw)
      return 7;
  }

  return 0;
}

// Named coroutine for T04: no-token co_await on both adapted views.
template <class SendView, class RecvView>
asio::awaitable<void> t04_adapted_chain_impl(SendView send_view,
                                             RecvView recv_view,
                                             udp::endpoint destination,
                                             std::array<char, 8>* storage,
                                             std::array<recv_desc, 1>* rx,
                                             int* completed) {
  const std::array<char, 2> payload{'m', 'v'};
  std::array<send_desc, 1> tx{};
  tx[0].buffers = asio::buffer(payload);
  tx[0].destination = destination;
  std::size_t sent = co_await send_view.async_sendmmsg_to_some(tx);
  if (sent != 1)
    throw std::runtime_error("t04: send did not return 1");
  std::size_t received =
      co_await recv_view.async_recvmmsg_from_some(*rx);
  if (received != 1)
    throw std::runtime_error("t04: receive did not return 1");
  (void)storage;
  if (completed)
    *completed = static_cast<int>(sent + received);
}

// T04: use_awaitable_t<>::as_default_on, adapt the *socket* first (before any
// view borrows it), then construct the view through CTAD from the adapted
// socket. The deduced executor type must equal the adapted socket's executor,
// and no-token calls must co_await directly.
int run_t04() {
  asio::io_context io;
  const udp::endpoint loopback(asio::ip::address_v4::loopback(), 0);
  socket_t sender(io, loopback);
  socket_t receiver(io, loopback);

  // Adapt the sockets first (never borrowed by a view before this point).
  auto adapted_sender =
      asio::use_awaitable_t<>::as_default_on(std::move(sender));
  auto adapted_receiver =
      asio::use_awaitable_t<>::as_default_on(std::move(receiver));

  // Construct views from the adapted sockets via CTAD.
  asio::mmsg::basic_mmsg_socket_view send_view(adapted_sender);
  asio::mmsg::basic_mmsg_socket_view recv_view(adapted_receiver);

  // The view's deduced executor type must equal the adapted socket's.
  static_assert(std::is_same_v<decltype(send_view)::executor_type,
                               decltype(adapted_sender)::executor_type>);
  static_assert(std::is_same_v<decltype(recv_view)::executor_type,
                               decltype(adapted_receiver)::executor_type>);
  static_assert(std::is_same_v<decltype(send_view)::executor_type,
                               decltype(recv_view)::executor_type>);

  std::array<char, 8> storage{};
  std::array<recv_desc, 1> rx{};
  rx[0].buffers = asio::buffer(storage);

  // The adapted receiver's local_endpoint() supplies the destination.
  const udp::endpoint destination = adapted_receiver.local_endpoint();

  int completions = 0;
  int inner_completed = 0;
  bool ok = run_case(
      io,
      t04_adapted_chain_impl(send_view, recv_view, destination, &storage, &rx,
                             &inner_completed),
      &completions);
  if (!ok || completions != 1 || inner_completed != 2)
    return 1;
  if (rx[0].bytes_transferred != 2 ||
      std::string_view(storage.data(), 2) != "mv")
    return 2;
  return 0;
}

// T05 (FX06 follow-up): as_default_on with use_awaitable_t<>,
// as_tuple_t<use_awaitable_t<>> and deferred_t. The original socket is not
// transferred; result shapes match. Every group keeps the send/receive results
// and completion counts, uses a distinct non-empty payload, checks run_case,
// the final completion count, each await's count, the tuple ecs, and that the
// deferred callbacks do not run before start.
template <class SendView, class RecvView>
asio::awaitable<void> t05_awaitable_chain(SendView send_view,
                                          RecvView recv_view,
                                          std::array<send_desc, 1>* tx,
                                          std::array<recv_desc, 1>* rx,
                                          std::size_t* sent_out,
                                          std::size_t* recv_out) {
  *sent_out = co_await send_view.async_sendmmsg_to_some(*tx);
  *recv_out = co_await recv_view.async_recvmmsg_from_some(*rx);
}

template <class SendView, class RecvView>
asio::awaitable<void> t05_tuple_chain(SendView send_view, RecvView recv_view,
                                      std::array<send_desc, 1>* tx,
                                      std::array<recv_desc, 1>* rx,
                                      std::size_t* sent_out,
                                      std::size_t* recv_out,
                                      asio::error_code* send_ec_out,
                                      asio::error_code* recv_ec_out) {
  auto [ec1, n1] = co_await send_view.async_sendmmsg_to_some(*tx);
  *send_ec_out = ec1;
  *sent_out = n1;
  if (ec1 || n1 != 1)
    throw std::runtime_error("t05 tuple: send did not complete ({},1)");
  auto [ec2, n2] = co_await recv_view.async_recvmmsg_from_some(*rx);
  *recv_ec_out = ec2;
  *recv_out = n2;
  if (ec2 || n2 != 1)
    throw std::runtime_error("t05 tuple: receive did not complete ({},1)");
}

// T05 result validator: completions==1, both counts 1, both ecs empty,
// written length matches and the source is the sender.
inline bool t05_result_ok(const asio::error_code& send_ec,
                          std::size_t sent, const asio::error_code& recv_ec,
                          std::size_t received, int completions,
                          std::size_t written, bool source_ok) {
  return completions == 1 && !send_ec && !recv_ec && sent == 1 &&
         received == 1 && written == 1 && source_ok;
}

int run_t05() {
  const udp::endpoint loopback(asio::ip::address_v4::loopback(), 0);

  // self-check: missing completion, non-empty ec, wrong count must fail.
  // Each sample prints its name, inputs, expected verdict and actual verdict.
  {
    const asio::error_code ok;
    const asio::error_code bad = asio::error::invalid_argument;
    auto check = [](const char* name, bool expect_ok, bool actual) {
      const bool match = (actual == expect_ok);
      std::fprintf(stderr,
                   "T05 [selfcheck] sample=%s expected=%s actual=%s "
                   "result=%s\n",
                   name, expect_ok ? "accept" : "reject",
                   actual ? "accept" : "reject", match ? "match" : "MISMATCH");
      return match;
    };
    if (!check("good", true,
               t05_result_ok(ok, 1, ok, 1, 1, 1, true)))
      return 90;
    if (!check("completions=0", false,
               t05_result_ok(ok, 1, ok, 1, 0, 1, true)))
      return 91;
    if (!check("recv_ec=invalid_argument", false,
               t05_result_ok(ok, 1, bad, 1, 1, 1, true)))
      return 92;
    if (!check("sent=2", false,
               t05_result_ok(ok, 2, ok, 1, 1, 1, true)))
      return 93;
    if (!check("written=2", false,
               t05_result_ok(ok, 1, ok, 1, 1, 2, true)))
      return 94;
    if (!check("source_ok=false", false,
               t05_result_ok(ok, 1, ok, 1, 1, 1, false)))
      return 95;
  }

  // ---- Group 1: use_awaitable_t<> as default ----
  {
    asio::io_context io;
    socket_t sender(io, loopback);
    socket_t receiver(io, loopback);
    const auto sender_ep = sender.local_endpoint();
    auto adapted_send =
        asio::use_awaitable_t<>::as_default_on(udp_mmsg_view(sender));
    auto adapted_recv =
        asio::use_awaitable_t<>::as_default_on(udp_mmsg_view(receiver));
    const std::array<char, 1> p{'1'};
    std::array<send_desc, 1> tx{};
    tx[0].buffers = asio::buffer(p);
    tx[0].destination = receiver.local_endpoint();
    std::array<char, 8> storage{};
    std::array<recv_desc, 1> rx{};
    rx[0].buffers = asio::buffer(storage);

    std::size_t sent = 0;
    std::size_t received = 0;
    int completions = 0;
    bool ok = false;
    try {
      ok = run_case(io,
                    t05_awaitable_chain(adapted_send, adapted_recv, &tx, &rx,
                                        &sent, &received),
                    &completions);
    } catch (const std::exception& e) {
      std::fprintf(stderr, "T05 [awaitable] exception: %s\n", e.what());
      return 10;
    }
    const bool source_ok =
        rx[0].source == sender_ep && sender.is_open() && receiver.is_open();
    const bool content_ok = storage[0] == '1';
    std::fprintf(stderr,
                 "T05 [awaitable] ok=%d completions=%d sent=%zu received=%zu "
                 "written=%zu content=%c source_ok=%d open=%d/%d\n",
                 ok ? 1 : 0, completions, sent, received,
                 rx[0].bytes_transferred, storage[0], source_ok ? 1 : 0,
                 sender.is_open() ? 1 : 0, receiver.is_open() ? 1 : 0);
    if (!ok || !content_ok ||
        !t05_result_ok({}, sent, {}, received, completions,
                        rx[0].bytes_transferred, source_ok)) {
      std::fprintf(stderr,
                   "T05 [awaitable] rejected: expected ok=1 completions=1 "
                   "sent=1 received=1 written=1 content=1 source_ok=1; got "
                   "ok=%d completions=%d sent=%zu received=%zu written=%zu "
                   "content=%d source_ok=%d open=%d/%d\n",
                   ok ? 1 : 0, completions, sent, received,
                   rx[0].bytes_transferred, content_ok ? 1 : 0,
                   source_ok ? 1 : 0, sender.is_open() ? 1 : 0,
                   receiver.is_open() ? 1 : 0);
      return 11;
    }
  }

  // ---- Group 2: as_tuple_t<use_awaitable_t<>> as default ----
  {
    asio::io_context io;
    socket_t sender(io, loopback);
    socket_t receiver(io, loopback);
    const auto sender_ep = sender.local_endpoint();
    auto adapted_send = asio::as_tuple_t<asio::use_awaitable_t<>>::as_default_on(
        udp_mmsg_view(sender));
    auto adapted_recv = asio::as_tuple_t<asio::use_awaitable_t<>>::as_default_on(
        udp_mmsg_view(receiver));
    const std::array<char, 1> p{'2'};
    std::array<send_desc, 1> tx{};
    tx[0].buffers = asio::buffer(p);
    tx[0].destination = receiver.local_endpoint();
    std::array<char, 8> storage{};
    std::array<recv_desc, 1> rx{};
    rx[0].buffers = asio::buffer(storage);

    std::size_t sent = 0;
    std::size_t received = 0;
    asio::error_code send_ec = asio::error::invalid_argument;
    asio::error_code recv_ec = asio::error::invalid_argument;
    int completions = 0;
    bool ok = false;
    try {
      ok = run_case(io,
                    t05_tuple_chain(adapted_send, adapted_recv, &tx, &rx,
                                    &sent, &received, &send_ec, &recv_ec),
                    &completions);
    } catch (const std::exception& e) {
      std::fprintf(stderr, "T05 [tuple] exception: %s\n", e.what());
      return 20;
    }
    const bool source_ok =
        rx[0].source == sender_ep && sender.is_open() && receiver.is_open();
    const bool content_ok = storage[0] == '2';
    std::fprintf(stderr,
                 "T05 [tuple] ok=%d completions=%d sent=%zu received=%zu "
                 "send_ec=%s recv_ec=%s written=%zu content=%c source_ok=%d\n",
                 ok ? 1 : 0, completions, sent, received,
                 mmsg_test::ec_text(send_ec).c_str(),
                 mmsg_test::ec_text(recv_ec).c_str(),
                 rx[0].bytes_transferred, storage[0], source_ok ? 1 : 0);
    if (!ok || !content_ok ||
        !t05_result_ok(send_ec, sent, recv_ec, received, completions,
                       rx[0].bytes_transferred, source_ok)) {
      std::fprintf(stderr,
                   "T05 [tuple] rejected: expected ok=1 completions=1 sent=1 "
                   "received=1 send_ec=ok recv_ec=ok written=1 content=1 "
                   "source_ok=1; got ok=%d completions=%d sent=%zu "
                   "received=%zu send_ec=%s recv_ec=%s written=%zu content=%d "
                   "source_ok=%d open=%d/%d\n",
                   ok ? 1 : 0, completions, sent, received,
                   mmsg_test::ec_text(send_ec).c_str(),
                   mmsg_test::ec_text(recv_ec).c_str(),
                   rx[0].bytes_transferred, content_ok ? 1 : 0,
                   source_ok ? 1 : 0, sender.is_open() ? 1 : 0,
                   receiver.is_open() ? 1 : 0);
      return 21;
    }
  }

  // ---- Group 3: deferred_t as default ----
  {
    asio::io_context io;
    socket_t sender(io, loopback);
    socket_t receiver(io, loopback);
    const auto sender_ep = sender.local_endpoint();
    auto adapted_send =
        asio::deferred_t::as_default_on(udp_mmsg_view(sender));
    auto adapted_recv =
        asio::deferred_t::as_default_on(udp_mmsg_view(receiver));
    const std::array<char, 1> p{'3'};
    std::array<send_desc, 1> tx{};
    tx[0].buffers = asio::buffer(p);
    tx[0].destination = receiver.local_endpoint();
    std::array<char, 8> storage{};
    std::array<recv_desc, 1> rx{};
    rx[0].buffers = asio::buffer(storage);
    auto sop = adapted_send.async_sendmmsg_to_some(tx);
    auto rop = adapted_recv.async_recvmmsg_from_some(rx);
    int send_calls = 0;
    int recv_calls = 0;
    asio::error_code send_ec = asio::error::invalid_argument;
    asio::error_code recv_ec = asio::error::invalid_argument;
    std::size_t sent = 0;
    std::size_t received = 0;
    std::move(sop)([&](asio::error_code ec, std::size_t n) {
      ++send_calls;
      send_ec = ec;
      sent = n;
    });
    std::move(rop)([&](asio::error_code ec, std::size_t n) {
      ++recv_calls;
      recv_ec = ec;
      received = n;
    });
    // Calls before driving io (must be 0/0).
    const int send_calls_before_run = send_calls;
    const int recv_calls_before_run = recv_calls;
    if (send_calls != 0 || recv_calls != 0) {
      std::fprintf(stderr,
                   "T05 [deferred] callback ran before run: send=%d recv=%d "
                   "expected=(0,0)\n",
                   send_calls, recv_calls);
      return 30;
    }
    io.run();
    const bool source_ok =
        rx[0].source == sender_ep && sender.is_open() && receiver.is_open();
    const bool content_ok = storage[0] == '3';
    std::fprintf(stderr,
                 "T05 [deferred] calls_before_run=%d/%d send_calls=%d "
                 "recv_calls=%d send=(%s,%zu) recv=(%s,%zu) written=%zu "
                 "content=%c source_ok=%d open=%d/%d\n",
                 send_calls_before_run, recv_calls_before_run, send_calls,
                 recv_calls, mmsg_test::ec_text(send_ec).c_str(), sent,
                 mmsg_test::ec_text(recv_ec).c_str(), received,
                 rx[0].bytes_transferred, storage[0], source_ok ? 1 : 0,
                 sender.is_open() ? 1 : 0, receiver.is_open() ? 1 : 0);
    if (send_calls != 1 || recv_calls != 1 || !content_ok ||
        !t05_result_ok(send_ec, sent, recv_ec, received, 1,
                       rx[0].bytes_transferred, source_ok)) {
      std::fprintf(stderr,
                   "T05 [deferred] rejected: expected send_calls=1 "
                   "recv_calls=1 send=(ok,1) recv=(ok,1) written=1 content=1 "
                   "source_ok=1; got send_calls=%d recv_calls=%d send=(%s,%zu) "
                   "recv=(%s,%zu) written=%zu content=%d source_ok=%d\n",
                   send_calls, recv_calls,
                   mmsg_test::ec_text(send_ec).c_str(), sent,
                   mmsg_test::ec_text(recv_ec).c_str(), received,
                   rx[0].bytes_transferred, content_ok ? 1 : 0,
                   source_ok ? 1 : 0);
      return 31;
    }
  }

  return 0;
}

// T06: as_tuple(use_awaitable) and redirect_error(use_awaitable, ec).
// FX06 follow-up: both groups record success/invalid-flags results and check
// n3==0, full error_code equality, run_case success and exactly one final
// completion; a dedicated validator rejects (invalid_argument,1) and 0
// completions.
template <class SendView, class RecvView>
asio::awaitable<void> t06_tuple_chain(SendView send_view, RecvView recv_view,
                                      std::array<send_desc, 1>* tx,
                                      std::array<recv_desc, 1>* rx,
                                      asio::error_code* ec1_out,
                                      std::size_t* n1_out,
                                      asio::error_code* ec2_out,
                                      std::size_t* n2_out,
                                      asio::error_code* ec3_out,
                                      std::size_t* n3_out, bool* reached_end) {
  auto [ec1, n1] = co_await send_view.async_sendmmsg_to_some(
      *tx, asio::as_tuple(asio::use_awaitable));
  *ec1_out = ec1;
  *n1_out = n1;
  if (ec1 || n1 != 1)
    throw std::runtime_error("t06 tuple: send mismatch");
  auto [ec2, n2] = co_await recv_view.async_recvmmsg_from_some(
      *rx, asio::as_tuple(asio::use_awaitable));
  *ec2_out = ec2;
  *n2_out = n2;
  if (ec2 || n2 != 1)
    throw std::runtime_error("t06 tuple: receive mismatch");
  auto [ec3, n3] = co_await send_view.async_sendmmsg_to_some(
      *tx, 1, asio::as_tuple(asio::use_awaitable));
  *ec3_out = ec3;
  *n3_out = n3;
  if (ec3 != asio::error::invalid_argument || n3 != 0)
    throw std::runtime_error("t06 tuple: invalid flags mismatch");
  *reached_end = true;
}

template <class SendView>
asio::awaitable<void> t06_redirect_chain(SendView send_view,
                                         std::array<send_desc, 1>* tx,
                                         asio::error_code* ok_ec,
                                         std::size_t* ok_n,
                                         asio::error_code* bad_ec,
                                         std::size_t* bad_n,
                                         bool* reached_end) {
  *ok_n = co_await send_view.async_sendmmsg_to_some(
      *tx, asio::redirect_error(asio::use_awaitable, *ok_ec));
  if (*ok_ec || *ok_n != 1)
    throw std::runtime_error("t06 redirect: success mismatch");
  *bad_n = co_await send_view.async_sendmmsg_to_some(
      *tx, 1, asio::redirect_error(asio::use_awaitable, *bad_ec));
  if (*bad_ec != asio::error::invalid_argument || *bad_n != 0)
    throw std::runtime_error("t06 redirect: invalid flags mismatch");
  *reached_end = true;
}

// T06 validator: both results must be exact and the coroutine must have
// completed exactly once and reached the final assertion.
inline bool t06_pair_ok(const asio::error_code& ok_ec, std::size_t ok_n,
                        const asio::error_code& bad_ec, std::size_t bad_n,
                        int completions, bool reached_end) {
  return completions == 1 && reached_end && !ok_ec && ok_n == 1 &&
         bad_ec == asio::error::invalid_argument && bad_n == 0;
}

int run_t06() {
  const udp::endpoint loopback(asio::ip::address_v4::loopback(), 0);

  // Validator self-check: wrong count/ec/completion must be rejected. Each
  // sample prints its name, inputs, expected and actual verdict.
  {
    const asio::error_code ok;
    const asio::error_code bad = asio::error::invalid_argument;
    auto check = [](const char* name, bool expect_ok, bool actual) {
      const bool match = (actual == expect_ok);
      std::fprintf(stderr,
                   "T06 [selfcheck] sample=%s expected=%s actual=%s "
                   "result=%s\n",
                   name, expect_ok ? "accept" : "reject",
                   actual ? "accept" : "reject", match ? "match" : "MISMATCH");
      return match;
    };
    if (!check("good", true, t06_pair_ok(ok, 1, bad, 0, 1, true)))
      return 90;
    if (!check("bad_n=1", false, t06_pair_ok(ok, 1, bad, 1, 1, true)))
      return 91;
    if (!check("bad_ec=ok", false, t06_pair_ok(ok, 1, ok, 0, 1, true)))
      return 92;
    if (!check("ok_n=2", false, t06_pair_ok(ok, 2, bad, 0, 1, true)))
      return 93;
    if (!check("completions=0", false, t06_pair_ok(ok, 1, bad, 0, 0, true)))
      return 94;
    if (!check("reached_end=false", false,
               t06_pair_ok(ok, 1, bad, 0, 1, false)))
      return 95;
  }

  // as_tuple success and error.
  {
    asio::io_context io;
    socket_t sender(io, loopback);
    socket_t receiver(io, loopback);
    udp_mmsg_view send_view(sender);
    udp_mmsg_view recv_view(receiver);
    std::array<char, 8> storage{};
    std::array<recv_desc, 1> rx{};
    rx[0].buffers = asio::buffer(storage);
    const std::array<char, 1> p{'t'};
    std::array<send_desc, 1> tx{};
    tx[0].buffers = asio::buffer(p);
    tx[0].destination = receiver.local_endpoint();

    asio::error_code ec1 = asio::error::invalid_argument;
    asio::error_code ec2 = asio::error::invalid_argument;
    asio::error_code ec3;
    std::size_t n1 = 0, n2 = 0, n3 = 77;
    bool reached_end = false;
    int completions = 0;
    bool ok = false;
    try {
      ok = run_case(io,
                    t06_tuple_chain(send_view, recv_view, &tx, &rx, &ec1, &n1,
                                    &ec2, &n2, &ec3, &n3, &reached_end),
                    &completions);
    } catch (const std::exception& e) {
      std::fprintf(stderr, "T06 [tuple] exception: %s\n", e.what());
      return 10;
    }
    std::fprintf(stderr,
                 "T06 [tuple] ok=%d completions=%d reached_end=%d "
                 "send=(%s,%zu) recv=(%s,%zu) bad=(%s,%zu)\n",
                 ok ? 1 : 0, completions, reached_end ? 1 : 0,
                 mmsg_test::ec_text(ec1).c_str(), n1,
                 mmsg_test::ec_text(ec2).c_str(), n2,
                 mmsg_test::ec_text(ec3).c_str(), n3);
    // Shared result validator: (ok_ec=ec1, ok_n=n1, bad_ec=ec3, bad_n=n3,
    // completions, reached_end) through t06_pair_ok; receive ec2/n2 is kept
    // separately as the tuple receive result.
    if (!ok || ec2 || n2 != 1 ||
        !t06_pair_ok(ec1, n1, ec3, n3, completions, reached_end)) {
      std::fprintf(stderr,
                   "T06 [tuple] rejected: expected ok=1 ec2=ok n2=1 and "
                   "t06_pair_ok(ec1=ok,n1=1,ec3=invalid_argument,n3=0,"
                   "completions=1,reached_end=1); got ok=%d ec1=%s n1=%zu "
                   "ec2=%s n2=%zu ec3=%s n3=%zu completions=%d "
                   "reached_end=%d\n",
                   ok ? 1 : 0, mmsg_test::ec_text(ec1).c_str(), n1,
                   mmsg_test::ec_text(ec2).c_str(), n2,
                   mmsg_test::ec_text(ec3).c_str(), n3, completions,
                   reached_end ? 1 : 0);
      return 11;
    }
  }

  // redirect_error: success returns n; error goes into the external ec.
  {
    asio::io_context io;
    socket_t sender(io, loopback);
    socket_t receiver(io, loopback);
    udp_mmsg_view send_view(sender);
    const std::array<char, 1> p{'r'};
    std::array<send_desc, 1> tx{};
    tx[0].buffers = asio::buffer(p);
    tx[0].destination = receiver.local_endpoint();

    asio::error_code ok_ec = asio::error::invalid_argument;
    asio::error_code bad_ec;
    std::size_t ok_n = 0, bad_n = 77;
    bool reached_end = false;
    int completions = 0;
    bool ok = false;
    try {
      ok = run_case(io,
                    t06_redirect_chain(send_view, &tx, &ok_ec, &ok_n, &bad_ec,
                                       &bad_n, &reached_end),
                    &completions);
    } catch (const std::exception& e) {
      std::fprintf(stderr, "T06 [redirect] exception: %s\n", e.what());
      return 20;
    }
    std::fprintf(stderr,
                 "T06 [redirect] ok=%d completions=%d reached_end=%d "
                 "success=(%s,%zu) bad=(%s,%zu)\n",
                 ok ? 1 : 0, completions, reached_end ? 1 : 0,
                 mmsg_test::ec_text(ok_ec).c_str(), ok_n,
                 mmsg_test::ec_text(bad_ec).c_str(), bad_n);
    if (!ok ||
        !t06_pair_ok(ok_ec, ok_n, bad_ec, bad_n, completions, reached_end)) {
      std::fprintf(stderr,
                   "T06 [redirect] rejected: expected ok=1 and "
                   "t06_pair_ok(ok_ec=ok,ok_n=1,bad_ec=invalid_argument,"
                   "bad_n=0,completions=1,reached_end=1); got ok=%d "
                   "ok_ec=%s ok_n=%zu bad_ec=%s bad_n=%zu completions=%d "
                   "reached_end=%d\n",
                   ok ? 1 : 0, mmsg_test::ec_text(ok_ec).c_str(), ok_n,
                   mmsg_test::ec_text(bad_ec).c_str(), bad_n, completions,
                   reached_end ? 1 : 0);
      return 21;
    }
  }

  return 0;
}

// T07: cancel_after limits an empty read -> operation_aborted, 0; a later read
// on the same direction succeeds.
int run_t07() {
  asio::io_context io;
  const udp::endpoint loopback(asio::ip::address_v4::loopback(), 0);
  socket_t sender(io, loopback);
  socket_t receiver(io, loopback);
  udp_mmsg_view recv_view(receiver);

  std::array<char, 8> storage{};
  std::array<recv_desc, 1> rx{};
  rx[0].buffers = asio::buffer(storage);

  bool ok = true;
  run_case(io, [&]() -> asio::awaitable<void> {
    auto [ec, n] = co_await recv_view.async_recvmmsg_from_some(
        rx, asio::cancel_after(50ms, asio::as_tuple(asio::use_awaitable)));
    if (ec != asio::error::operation_aborted || n != 0)
      ok = false;
  }());
  if (!ok)
    return 1;

  // A subsequent read succeeds after a packet is sent.
  io.restart();
  const std::array<char, 2> payload{'o', 'k'};
  asio::post(io, [&] {
    sender.send_to(asio::buffer(payload), receiver.local_endpoint());
  });
  run_case(io, [&]() -> asio::awaitable<void> {
    auto n =
        co_await recv_view.async_recvmmsg_from_some(rx, asio::use_awaitable);
    if (n != 1)
      ok = false;
  }());
  if (!ok || rx[0].bytes_transferred != 2)
    return 2;

  return 0;
}

// T08 (T08-R2): awaitable_operators::operator|| on one receiver and one
// io_context across two rounds. Each round has its own timer, rx and record.
// The timer side is a named coroutine `observed_wait` that counts entries and
// exits; a cancelled timer records operation_aborted and rethrows.
struct t08_wait_record {
  int entered = 0;
  int finished = 0;
  bool succeeded = false;
  asio::error_code ec{};
};

asio::awaitable<void> t08_observed_wait(asio::steady_timer& timer,
                                        t08_wait_record* rec) {
  ++rec->entered;
  try {
    co_await timer.async_wait(asio::use_awaitable);
    rec->succeeded = true;
    ++rec->finished;
  } catch (const asio::system_error& e) {
    rec->ec = e.code();
    ++rec->finished;
    throw;
  }
}

// T08 round validator: the timer side must have been entered and finished
// exactly once; when the read won (index 0), the timer must have failed with
// operation_aborted rather than succeeding. When the timer won (index 1), the
// timer must have succeeded and the read metadata must be untouched.
inline bool t08_round_ok(int variant, const t08_wait_record& timer_rec,
                         bool timer_expected_success) {
  if (timer_rec.entered != 1 || timer_rec.finished != 1)
    return false;
  if (variant == 1)
    return timer_expected_success && timer_rec.succeeded &&
           !timer_rec.ec;
  if (variant == 0)
    return !timer_expected_success && !timer_rec.succeeded &&
           timer_rec.ec == asio::error::operation_aborted;
  return false;
}

int run_t08() {
  using namespace asio::experimental::awaitable_operators;
  const udp::endpoint loopback(asio::ip::address_v4::loopback(), 0);

  // Validator self-check: "read won but timer succeeded/not finished" must be
  // rejected; the real round-1 and round-2 shapes must be accepted.
  {
    t08_wait_record ok_aborted;
    ok_aborted.entered = 1;
    ok_aborted.finished = 1;
    ok_aborted.succeeded = false;
    ok_aborted.ec = asio::error::operation_aborted;
    if (!t08_round_ok(0, ok_aborted, false)) {
      std::fprintf(stderr,
                   "T08 [selfcheck] valid cancelled-timer record rejected\n");
      return 90;
    }
    t08_wait_record ok_timer;
    ok_timer.entered = 1;
    ok_timer.finished = 1;
    ok_timer.succeeded = true;
    if (!t08_round_ok(1, ok_timer, true)) {
      std::fprintf(stderr,
                   "T08 [selfcheck] valid timer-win record rejected\n");
      return 91;
    }
    t08_wait_record read_but_succeeded = ok_timer;
    if (t08_round_ok(0, read_but_succeeded, false)) {
      std::fprintf(stderr,
                   "T08 [selfcheck] read-win with successful timer accepted "
                   "(expected reject)\n");
      return 92;
    }
    t08_wait_record not_finished = ok_aborted;
    not_finished.finished = 0;
    if (t08_round_ok(0, not_finished, false)) {
      std::fprintf(stderr,
                   "T08 [selfcheck] read-win with unfinished timer accepted "
                   "(expected reject)\n");
      return 93;
    }
    t08_wait_record entered_twice = ok_aborted;
    entered_twice.entered = 2;
    if (t08_round_ok(0, entered_twice, false)) {
      std::fprintf(stderr,
                   "T08 [selfcheck] read-win with timer entered twice accepted "
                   "(expected reject)\n");
      return 94;
    }
  }

  // One io_context and one receiver for both rounds; cached endpoint.
  asio::io_context io;
  socket_t sender(io, loopback);
  socket_t receiver(io, loopback);
  udp_mmsg_view recv_view(receiver);
  const udp::endpoint receiver_ep = receiver.local_endpoint();

  // ---- Round 1: empty queue, timer wins ----
  {
    asio::steady_timer timer(io, 30ms);
    std::array<char, 8> storage{};
    std::array<recv_desc, 1> rx{};
    rx[0].buffers = asio::buffer(storage);
    rx[0].bytes_transferred = 777;
    rx[0].flags = 5;
    rx[0].source = udp::endpoint(asio::ip::address_v4::loopback(), 4444);
    const auto sentinel_source = rx[0].source;
    t08_wait_record wait_rec;

    int index = -1;
    int completions = 0;
    bool ok = false;
    try {
      ok = run_case(io,
                    [&]() -> asio::awaitable<void> {
                      auto result = co_await (
                          recv_view.async_recvmmsg_from_some(
                              rx, asio::as_tuple(asio::use_awaitable)) ||
                          t08_observed_wait(timer, &wait_rec));
                      index = result.valueless_by_exception()
                                  ? -1 : static_cast<int>(result.index());
                    }(),
                    &completions);
    } catch (const std::exception& e) {
      std::fprintf(stderr,
                   "T08 [timer-win] exception: %s (completions=%d variant=%d "
                   "timer entered=%d finished=%d succeeded=%d ec=%s)\n",
                   e.what(), completions, index, wait_rec.entered,
                   wait_rec.finished, wait_rec.succeeded ? 1 : 0,
                   mmsg_test::ec_text(wait_rec.ec).c_str());
      return 10;
    }
    std::fprintf(stderr,
                 "T08 [timer-win] ok=%d completions=%d variant=%d "
                 "timer=(entered=%d finished=%d succeeded=%d ec=%s) "
                 "rx=(bytes=%zu flags=%d port=%u)\n",
                 ok ? 1 : 0, completions, index, wait_rec.entered,
                 wait_rec.finished, wait_rec.succeeded ? 1 : 0,
                 mmsg_test::ec_text(wait_rec.ec).c_str(),
                 rx[0].bytes_transferred, static_cast<int>(rx[0].flags),
                 rx[0].source.port());
    if (!ok || completions != 1 || index != 1)
      return 11;
    if (!t08_round_ok(index, wait_rec, true)) {
      std::fprintf(stderr,
                   "T08 [timer-win] timer record rejected: expected entered=1 "
                   "finished=1 succeeded=1\n");
      return 15;
    }
    if (rx[0].bytes_transferred != 777 || rx[0].flags != 5 ||
        rx[0].source != sentinel_source) {
      std::fprintf(stderr,
                   "T08 [timer-win] metadata changed: expected (777,5,%u) got "
                   "(%zu,%d,%u)\n",
                   sentinel_source.port(), rx[0].bytes_transferred,
                   static_cast<int>(rx[0].flags), rx[0].source.port());
      return 12; // metadata must stay untouched when the timer wins
    }
  }

  // ---- Round 2: pre-queued "wi" on the SAME receiver, read wins ----
  io.restart();
  {
    asio::steady_timer timer(io, 1000ms);
    const std::array<char, 2> payload{'w', 'i'};
    const auto sender_ep = sender.local_endpoint();
    sender.send_to(asio::buffer(payload), receiver_ep);
    asio::error_code avail_ec;
    if (receiver.available(avail_ec) == 0 || avail_ec) {
      std::fprintf(stderr,
                   "T08 [read-win] precondition: packet not readable "
                   "(available=%zu ec=%s)\n",
                   receiver.available(avail_ec),
                   mmsg_test::ec_text(avail_ec).c_str());
      return 20;
    }

    std::array<char, 8> storage{};
    std::array<recv_desc, 1> rx{};
    rx[0].buffers = asio::buffer(storage);
    rx[0].bytes_transferred = 888;
    rx[0].flags = 6;
    rx[0].source = udp::endpoint(asio::ip::address_v4::loopback(), 5555);
    t08_wait_record wait_rec;

    int index = -1;
    asio::error_code read_ec = asio::error::invalid_argument;
    std::size_t read_n = 0;
    int completions = 0;
    bool ok = false;
    try {
      ok = run_case(io,
                    [&]() -> asio::awaitable<void> {
                      auto result = co_await (
                          recv_view.async_recvmmsg_from_some(
                              rx, asio::as_tuple(asio::use_awaitable)) ||
                          t08_observed_wait(timer, &wait_rec));
                      index = result.valueless_by_exception()
                                  ? -1 : static_cast<int>(result.index());
                      if (index == 0) {
                        auto [ec, n] = std::get<0>(result);
                        read_ec = ec;
                        read_n = n;
                      }
                    }(),
                    &completions);
    } catch (const std::exception& e) {
      std::fprintf(stderr,
                   "T08 [read-win] exception: %s (completions=%d variant=%d "
                   "timer entered=%d finished=%d succeeded=%d ec=%s)\n",
                   e.what(), completions, index, wait_rec.entered,
                   wait_rec.finished, wait_rec.succeeded ? 1 : 0,
                   mmsg_test::ec_text(wait_rec.ec).c_str());
      return 21;
    }
    std::fprintf(stderr,
                 "T08 [read-win] ok=%d completions=%d variant=%d read=(%s,%zu) "
                 "timer=(entered=%d finished=%d succeeded=%d ec=%s) "
                 "written=%zu flags=%d content=%.2s source_ok=%d\n",
                 ok ? 1 : 0, completions, index,
                 mmsg_test::ec_text(read_ec).c_str(), read_n,
                 wait_rec.entered, wait_rec.finished,
                 wait_rec.succeeded ? 1 : 0,
                 mmsg_test::ec_text(wait_rec.ec).c_str(),
                 rx[0].bytes_transferred, static_cast<int>(rx[0].flags),
                 storage.data(), rx[0].source == sender_ep ? 1 : 0);
    if (!ok || completions != 1 || index != 0)
      return 22;
    if (!t08_round_ok(index, wait_rec, false)) {
      std::fprintf(stderr,
                   "T08 [read-win] timer record rejected: expected entered=1 "
                   "finished=1 succeeded=0 ec=operation_aborted; got "
                   "entered=%d finished=%d succeeded=%d ec=%s\n",
                   wait_rec.entered, wait_rec.finished,
                   wait_rec.succeeded ? 1 : 0,
                   mmsg_test::ec_text(wait_rec.ec).c_str());
      return 28;
    }
    if (read_ec || read_n != 1)
      return 23;
    if (rx[0].bytes_transferred != 2 || rx[0].flags != 0 ||
        storage[0] != 'w' || storage[1] != 'i')
      return 24;
    if (rx[0].source != sender_ep) {
      std::fprintf(stderr, "T08 [read-win] source port=%u expected=%u\n",
                   rx[0].source.port(), sender_ep.port());
      return 25;
    }

    // Auxiliary: the cancelled timer leaves no pending handler; io.run()
    // returns immediately with zero handlers.
    io.restart();
    const std::size_t leftover = io.run();
    if (leftover != 0) {
      std::fprintf(stderr,
                   "T08 [read-win] timer not cancelled: io.run() ran %zu "
                   "handlers\n",
                   leftover);
      return 26;
    }

    // No leftover consumption: the next native non-blocking read is empty.
    receiver.non_blocking(true);
    std::array<char, 8> probe_buf{};
    udp::endpoint probe_from;
    asio::error_code probe_ec;
    receiver.receive_from(asio::buffer(probe_buf), probe_from, 0, probe_ec);
    if (probe_ec != asio::error::would_block) {
      std::fprintf(stderr,
                   "T08 [read-win] expected would_block on native read; got "
                   "%s\n",
                   mmsg_test::ec_text(probe_ec).c_str());
      return 27;
    }
  }

  return 0;
}

// T09 (FX06 follow-up): operator&& with one read and one write on the same
// socket, echoed by a native asynchronous peer. The peer's receive is armed
// before entering the coroutine; it verifies ec/2 bytes/source and only then
// sends the echo back. Both native callbacks check errors, byte counts and
// call counts; a peer error records status and a bounded watchdog cancels the
// pending read so the test fails visibly instead of hanging.
//
// T09-R3: per-socket cancel records and a single-shot cleanup entry shared by
// the formal cleanup_abort path and the local counting self-check.
struct t09_cancel_record {
  bool attempted = false;
  int count = 0;
  asio::error_code ec{};
};

struct t09_cleanup_state {
  bool cleanup_entered = false;
  bool first_failure_recorded = false;
  std::string first_failure;
  t09_cancel_record a;
  t09_cancel_record b;
};

inline std::string t09_cancel_text(const t09_cancel_record& r) {
  return r.attempted ? mmsg_test::ec_text(r.ec) : std::string("NOT-RUN");
}

// First entry records the root cause and performs each ec-overload cancel
// exactly once; later entries must not reset the root cause, overwrite the
// recorded results or repeat the cancel operations.
template <class CancelA, class CancelB>
inline void t09_cleanup_enter(t09_cleanup_state& st, const char* where,
                              CancelA cancel_a, CancelB cancel_b) {
  if (!st.first_failure_recorded) {
    st.first_failure_recorded = true;
    st.first_failure = where;
  }
  if (st.cleanup_entered)
    return;
  st.cleanup_entered = true;
  st.a.attempted = true;
  ++st.a.count;
  st.a.ec = cancel_a();
  st.b.attempted = true;
  ++st.b.count;
  st.b.ec = cancel_b();
}

int run_t09() {
  using namespace asio::experimental::awaitable_operators;
  asio::io_context io;
  const udp::endpoint loopback(asio::ip::address_v4::loopback(), 0);
  socket_t a(io, loopback);
  socket_t b(io, loopback);

  // T09-R3 self-check: two independent local counting actions passed through
  // the same cleanup entry twice. Only the first entry runs both actions
  // (A/B each 1) and the first failure reason is kept unchanged.
  {
    t09_cleanup_state sc;
    int sc_a_calls = 0;
    int sc_b_calls = 0;
    auto sc_a = [&]() {
      ++sc_a_calls;
      return asio::error_code();
    };
    auto sc_b = [&]() {
      ++sc_b_calls;
      return asio::error_code(asio::error::operation_aborted);
    };
    t09_cleanup_enter(sc, "selfcheck-first", sc_a, sc_b);
    t09_cleanup_enter(sc, "selfcheck-second", sc_a, sc_b);
    const bool sc_ok = sc.cleanup_entered && sc.first_failure_recorded &&
                       sc.first_failure == "selfcheck-first" &&
                       sc_a_calls == 1 && sc_b_calls == 1 && sc.a.attempted &&
                       sc.b.attempted && sc.a.count == 1 && sc.b.count == 1 &&
                       !sc.a.ec && sc.b.ec == asio::error::operation_aborted;
    std::fprintf(stderr,
                 "T09 [cleanup-selfcheck] entered=%d first_failure=%s "
                 "a=(calls=%d attempted=%d count=%d ec=%s) "
                 "b=(calls=%d attempted=%d count=%d ec=%s) result=%s\n",
                 sc.cleanup_entered ? 1 : 0,
                 sc.first_failure.empty() ? "none" : sc.first_failure.c_str(),
                 sc_a_calls, sc.a.attempted ? 1 : 0, sc.a.count,
                 t09_cancel_text(sc.a).c_str(), sc_b_calls,
                 sc.b.attempted ? 1 : 0, sc.b.count,
                 t09_cancel_text(sc.b).c_str(), sc_ok ? "match" : "MISMATCH");
    if (!sc_ok) {
      std::fprintf(stderr,
                   "T09 [cleanup-selfcheck] rejected: expected first_failure="
                   "selfcheck-first a=(1/1) b=(1/1) after two entries\n");
      return 20;
    }
  }

  std::array<char, 8> storage{};
  std::array<recv_desc, 1> rx{};
  rx[0].buffers = asio::buffer(storage);
  const std::array<char, 2> payload{'e', 'c'};
  std::array<send_desc, 1> tx{};
  tx[0].buffers = asio::buffer(payload);
  tx[0].destination = b.local_endpoint();
  udp_mmsg_view a_view(a);

  // Peer state owned by this frame and outliving io.run().
  std::array<char, 8> peer_storage{};
  udp::endpoint peer_from;
  asio::error_code peer_recv_ec = asio::error::invalid_argument;
  asio::error_code peer_send_ec = asio::error::invalid_argument;
  std::size_t peer_got = 0;
  std::size_t peer_sent = 0;
  int peer_recv_calls = 0;
  int peer_send_calls = 0;
  bool peer_source_ok = false;
  bool peer_content_ok = false;
  bool peer_error = false;
  bool watchdog_fired = false;
  t09_cleanup_state cleanup_state;
  asio::steady_timer watchdog(io, 2000ms);

  // Error/exception cleanup: single-shot cancel of both sockets through their
  // ec overloads, preserving the first failure reason and recording each
  // socket's actual cancel result (not attempted stays NOT-RUN).
  auto cleanup_abort = [&](const char* where) {
    t09_cleanup_enter(
        cleanup_state, where,
        [&]() {
          asio::error_code ec;
          a.cancel(ec);
          return ec;
        },
        [&]() {
          asio::error_code ec;
          b.cancel(ec);
          return ec;
        });
  };

  // Arm the native async peer receive before the coroutine starts.
  b.async_receive_from(
      asio::buffer(peer_storage), peer_from,
      [&](asio::error_code ec, std::size_t got) {
        ++peer_recv_calls;
        peer_recv_ec = ec;
        peer_got = got;
        if (ec || got != 2) {
          peer_error = true;
          cleanup_abort("peer-receive");
          return;
        }
        peer_source_ok = (peer_from == a.local_endpoint());
        peer_content_ok = (peer_storage[0] == 'e' && peer_storage[1] == 'c');
        if (!peer_source_ok || !peer_content_ok) {
          peer_error = true;
          cleanup_abort("peer-source-or-content");
          return;
        }
        b.async_send_to(asio::buffer(peer_storage.data(), 2), peer_from,
                        [&](asio::error_code ec2, std::size_t sent) {
                          ++peer_send_calls;
                          peer_send_ec = ec2;
                          peer_sent = sent;
                          if (ec2 || sent != 2) {
                            peer_error = true;
                            cleanup_abort("peer-send");
                          }
                        });
      });
  watchdog.async_wait([&](asio::error_code ec) {
    if (!ec) {
      watchdog_fired = true;
      // Watchdog timeout: cancel both endpoints (A's pending && operations and
      // B's pending receive/send) through their ec overloads.
      cleanup_abort("watchdog");
    }
  });

  std::size_t r_n = 0;
  std::size_t w_n = 0;
  int completions = 0;
  bool ok = false;
  try {
    ok = run_case(io,
                  [&]() -> asio::awaitable<void> {
                    auto [r, w] = co_await (
                        a_view.async_recvmmsg_from_some(rx,
                                                        asio::use_awaitable) &&
                        a_view.async_sendmmsg_to_some(tx,
                                                      asio::use_awaitable));
                    r_n = r;
                    w_n = w;
                    // Normal completion: cancel the watchdog timer only; the
                    // timeout branch must not fire.
                    watchdog.cancel();
                  }(),
                  &completions);
  } catch (const std::exception& e) {
    cleanup_abort("exception");
    std::fprintf(stderr,
                 "T09 [&&] exception: %s; A=(r_n=%zu w_n=%zu) "
                 "peer_recv=(calls=%d %s %zu) peer_send=(calls=%d %s %zu) "
                 "watchdog_fired=%d first_failure=%s cancel=(a=%s b=%s) "
                 "cancel_count=(a=%d b=%d)\n",
                 e.what(), r_n, w_n, peer_recv_calls,
                 mmsg_test::ec_text(peer_recv_ec).c_str(), peer_got,
                 peer_send_calls, mmsg_test::ec_text(peer_send_ec).c_str(),
                 peer_sent, watchdog_fired ? 1 : 0,
                 cleanup_state.first_failure.empty()
                     ? "none"
                     : cleanup_state.first_failure.c_str(),
                 t09_cancel_text(cleanup_state.a).c_str(),
                 t09_cancel_text(cleanup_state.b).c_str(),
                 cleanup_state.a.count, cleanup_state.b.count);
    return 10;
  }
  std::fprintf(stderr,
               "T09 [&&] ok=%d completions=%d r_n=%zu w_n=%zu written=%zu "
               "content=%.2s source_ok=%d peer_recv=(calls=%d %s %zu) "
               "peer_send=(calls=%d %s %zu) peer_source_ok=%d "
               "peer_content_ok=%d peer_error=%d watchdog_fired=%d "
               "first_failure=%s cancel=(a=%s b=%s) "
               "cancel_count=(a=%d b=%d)\n",
               ok ? 1 : 0, completions, r_n, w_n, rx[0].bytes_transferred,
               storage.data(),
               rx[0].source == b.local_endpoint() ? 1 : 0, peer_recv_calls,
               mmsg_test::ec_text(peer_recv_ec).c_str(), peer_got,
               peer_send_calls, mmsg_test::ec_text(peer_send_ec).c_str(),
               peer_sent, peer_source_ok ? 1 : 0, peer_content_ok ? 1 : 0,
               peer_error ? 1 : 0, watchdog_fired ? 1 : 0,
               cleanup_state.first_failure.empty()
                   ? "none"
                   : cleanup_state.first_failure.c_str(),
               t09_cancel_text(cleanup_state.a).c_str(),
               t09_cancel_text(cleanup_state.b).c_str(),
               cleanup_state.a.count, cleanup_state.b.count);
  if (watchdog_fired || peer_error) {
    std::fprintf(stderr,
                 "T09 [&&] rejected: watchdog_fired=%d peer_error=%d "
                 "first_failure=%s\n",
                 watchdog_fired ? 1 : 0, peer_error ? 1 : 0,
                 cleanup_state.first_failure.empty()
                     ? "none"
                     : cleanup_state.first_failure.c_str());
    return 11;
  }
  if (!ok || completions != 1) {
    std::fprintf(stderr,
                 "T09 [&&] rejected: expected ok=1 completions=1; got ok=%d "
                 "completions=%d\n",
                 ok ? 1 : 0, completions);
    return 12;
  }
  if (r_n != 1 || w_n != 1) {
    std::fprintf(stderr,
                 "T09 [&&] rejected: expected r_n=1 w_n=1; got r_n=%zu "
                 "w_n=%zu\n",
                 r_n, w_n);
    return 13;
  }
  if (rx[0].bytes_transferred != 2 || rx[0].flags != 0 || storage[0] != 'e' ||
      storage[1] != 'c') {
    std::fprintf(stderr,
                 "T09 [&&] rejected: expected written=2 flags=0 content=ec; "
                 "got written=%zu flags=%d content=%.2s\n",
                 rx[0].bytes_transferred, static_cast<int>(rx[0].flags),
                 storage.data());
    return 14;
  }
  if (rx[0].source != b.local_endpoint()) {
    std::fprintf(stderr,
                 "T09 [&&] rejected: source port=%u expected=%u\n",
                 rx[0].source.port(), b.local_endpoint().port());
    return 15;
  }
  if (peer_recv_calls != 1 || peer_send_calls != 1) {
    std::fprintf(stderr,
                 "T09 [&&] rejected: expected peer_recv_calls=1 "
                 "peer_send_calls=1; got %d/%d\n",
                 peer_recv_calls, peer_send_calls);
    return 16;
  }
  if (peer_recv_ec || peer_send_ec) {
    std::fprintf(stderr,
                 "T09 [&&] rejected: expected peer ecs empty; got "
                 "peer_recv_ec=%s peer_send_ec=%s\n",
                 mmsg_test::ec_text(peer_recv_ec).c_str(),
                 mmsg_test::ec_text(peer_send_ec).c_str());
    return 17;
  }
  if (peer_got != 2 || peer_sent != 2) {
    std::fprintf(stderr,
                 "T09 [&&] rejected: expected peer_got=2 peer_sent=2; got "
                 "%zu/%zu\n",
                 peer_got, peer_sent);
    return 18;
  }
  if (!peer_source_ok || !peer_content_ok) {
    std::fprintf(stderr,
                 "T09 [&&] rejected: expected peer_source_ok=1 "
                 "peer_content_ok=1; got %d/%d\n",
                 peer_source_ok ? 1 : 0, peer_content_ok ? 1 : 0);
    return 19;
  }

  return 0;
}

// T10: distinguish immediate completion from suspended-then-completed paths.
// Each group uses its own io_context (I/O + normal associated executor) and a
// separate "other" context for the explicit immediate executor. Records
// running_in_this_thread() and an initiation-stack marker.
int run_t10() {
  const udp::endpoint loopback(asio::ip::address_v4::loopback(), 0);

  struct outcome_rec {
    int calls = 0;
    asio::error_code ec{};
    std::size_t count = 0;
    bool in_io = false;
    bool in_other = false;
    bool in_initiate_stack = false;
  };

  // Drive both contexts with bounded poll_one until both are drained (or a
  // bounded iteration cap is reached). Never blocks.
  auto drive_until_done = [](outcome_rec& rec, asio::io_context& io,
                             asio::io_context& other, int expected_calls) {
    for (int i = 0; i < 10000 && rec.calls < expected_calls; ++i) {
      if (io.stopped())
        io.restart();
      if (other.stopped())
        other.restart();
      std::size_t n = io.poll_one();
      std::size_t m = other.poll_one();
      if (n == 0 && m == 0) {
        if (io.stopped() || other.stopped())
          break;
        if (!io.poll() && !other.poll())
          break;
      }
    }
  };

  auto make_handler = [](outcome_rec& rec, asio::io_context& io,
                         asio::io_context& other, bool* initiate_marked) {
    return [&rec, &io, &other, initiate_marked](asio::error_code ec,
                                                std::size_t n) {
      ++rec.calls;
      rec.ec = ec;
      rec.count = n;
      rec.in_io = io.get_executor().running_in_this_thread() != 0;
      rec.in_other = other.get_executor().running_in_this_thread() != 0;
      rec.in_initiate_stack = *initiate_marked;
    };
  };

  // Unified per-scenario report + verdict.
  auto report = [](const char* scenario, bool explicit_mode,
                   int calls_after_initiate, const outcome_rec& rec,
                   const asio::error_code& expected_ec,
                   std::size_t expected_count, bool expect_in_other) {
    const bool ec_ok = (rec.ec == expected_ec);
    const bool n_ok = (rec.count == expected_count);
    const bool loc_ok = expect_in_other ? (rec.in_other && !rec.in_io)
                                        : (rec.in_io && !rec.in_other);
    const bool ok = calls_after_initiate == 0 && rec.calls == 1 && ec_ok &&
                    n_ok && loc_ok && !rec.in_initiate_stack;
    std::fprintf(stderr,
                 "T10 [%s mode=%s] calls_after_initiate=%d calls=%d ec=%s "
                 "expected_ec=%s n=%zu expected_n=%zu in_initiate_stack=%d "
                 "in_io=%d in_other=%d expect_in_other=%d ok=%d\n",
                 scenario, explicit_mode ? "explicit" : "default",
                 calls_after_initiate, rec.calls,
                 mmsg_test::ec_text(rec.ec).c_str(),
                 mmsg_test::ec_text(expected_ec).c_str(), rec.count,
                 expected_count, rec.in_initiate_stack ? 1 : 0,
                 rec.in_io ? 1 : 0, rec.in_other ? 1 : 0,
                 expect_in_other ? 1 : 0, ok ? 1 : 0);
    return ok;
  };

  // ---- 1. empty batch ----
  {
    asio::io_context io;
    asio::io_context other;
    socket_t receiver(io, loopback);
    udp_mmsg_view view(receiver);
    std::span<recv_desc> empty;

    {
      outcome_rec rec;
      bool initiate_marked = true;
      view.async_recvmmsg_from_some(
          empty, make_handler(rec, io, other, &initiate_marked));
      initiate_marked = false;
      const int calls_after_initiate = rec.calls;
      drive_until_done(rec, io, other, 1);
      if (!report("empty-batch", false, calls_after_initiate, rec,
                  asio::error_code(), 0, false))
        return 1;
    }

    {
      io.restart();
      other.restart();
      outcome_rec rec;
      bool initiate_marked = true;
      view.async_recvmmsg_from_some(
          empty,
          asio::bind_immediate_executor(
              other.get_executor(),
              make_handler(rec, io, other, &initiate_marked)));
      initiate_marked = false;
      const int calls_after_initiate = rec.calls;
      drive_until_done(rec, io, other, 1);
      if (!report("empty-batch", true, calls_after_initiate, rec,
                  asio::error_code(), 0, true))
        return 2;
    }
  }

  // ---- 2. non-zero flags ----
  {
    asio::io_context io;
    asio::io_context other;
    socket_t receiver(io, loopback);
    udp_mmsg_view view(receiver);
    std::array<char, 4> storage{};
    std::array<recv_desc, 1> rx{};
    rx[0].buffers = asio::buffer(storage);

    {
      outcome_rec rec;
      bool initiate_marked = true;
      view.async_recvmmsg_from_some(
          rx, 1, make_handler(rec, io, other, &initiate_marked));
      initiate_marked = false;
      const int calls_after_initiate = rec.calls;
      drive_until_done(rec, io, other, 1);
      if (!report("nonzero-flags", false, calls_after_initiate, rec,
                  asio::error::invalid_argument, 0, false))
        return 3;
    }

    {
      io.restart();
      other.restart();
      outcome_rec rec;
      bool initiate_marked = true;
      view.async_recvmmsg_from_some(
          rx, 1,
          asio::bind_immediate_executor(
              other.get_executor(),
              make_handler(rec, io, other, &initiate_marked)));
      initiate_marked = false;
      const int calls_after_initiate = rec.calls;
      drive_until_done(rec, io, other, 1);
      if (!report("nonzero-flags", true, calls_after_initiate, rec,
                  asio::error::invalid_argument, 0, true))
        return 4;
    }
  }

  // ---- 3. pre-queued packet: fast path ----
  {
    asio::io_context io;
    asio::io_context other;
    socket_t sender(io, loopback);
    socket_t receiver(io, loopback);
    udp_mmsg_view view(receiver);
    const std::array<char, 2> payload{'p', 'q'};

    {
      sender.send_to(asio::buffer(payload), receiver.local_endpoint());
      asio::error_code avail_ec;
      if (receiver.available(avail_ec) == 0 || avail_ec) {
        std::fprintf(stderr,
                     "T10 [pre-queued default] precondition: packet not "
                     "readable (available=%zu ec=%s)\n",
                     receiver.available(avail_ec),
                     mmsg_test::ec_text(avail_ec).c_str());
        return 5;
      }

      std::array<char, 4> storage{};
      std::array<recv_desc, 1> rx{};
      rx[0].buffers = asio::buffer(storage);
      outcome_rec rec;
      bool initiate_marked = true;
      view.async_recvmmsg_from_some(
          rx, make_handler(rec, io, other, &initiate_marked));
      initiate_marked = false;
      const int calls_after_initiate = rec.calls;
      drive_until_done(rec, io, other, 1);
      if (!report("pre-queued", false, calls_after_initiate, rec,
                  asio::error_code(), 1, false))
        return 6;
      if (rx[0].bytes_transferred != 2) {
        std::fprintf(stderr,
                     "T10 [pre-queued default] written=%zu expected=2\n",
                     rx[0].bytes_transferred);
        return 7;
      }
    }

    {
      io.restart();
      other.restart();
      sender.send_to(asio::buffer(payload), receiver.local_endpoint());
      std::array<char, 4> storage{};
      std::array<recv_desc, 1> rx{};
      rx[0].buffers = asio::buffer(storage);
      outcome_rec rec;
      bool initiate_marked = true;
      view.async_recvmmsg_from_some(
          rx, asio::bind_immediate_executor(
                  other.get_executor(),
                  make_handler(rec, io, other, &initiate_marked)));
      initiate_marked = false;
      const int calls_after_initiate = rec.calls;
      drive_until_done(rec, io, other, 1);
      if (!report("pre-queued", true, calls_after_initiate, rec,
                  asio::error_code(), 1, true))
        return 8;
      if (rx[0].bytes_transferred != 2) {
        std::fprintf(stderr,
                     "T10 [pre-queued explicit] written=%zu expected=2\n",
                     rx[0].bytes_transferred);
        return 9;
      }
    }
  }

  // ---- 4. empty queue: suspends first, packet posted after initiation ----
  {
    asio::io_context io;
    asio::io_context other;
    socket_t sender(io, loopback);
    socket_t receiver(io, loopback);
    udp_mmsg_view view(receiver);
    const std::array<char, 2> payload{'s', 'u'};

    {
      std::array<char, 4> storage{};
      std::array<recv_desc, 1> rx{};
      rx[0].buffers = asio::buffer(storage);
      outcome_rec rec;
      bool initiate_marked = true;
      view.async_recvmmsg_from_some(
          rx, make_handler(rec, io, other, &initiate_marked));
      initiate_marked = false;
      const int calls_after_initiate = rec.calls;
      asio::post(io, [&] {
        sender.send_to(asio::buffer(payload), receiver.local_endpoint());
      });
      drive_until_done(rec, io, other, 1);
      if (!report("suspended-then-completed", false, calls_after_initiate,
                  rec, asio::error_code(), 1, false))
        return 10;
      if (rx[0].bytes_transferred != 2) {
        std::fprintf(stderr,
                     "T10 [suspended-then-completed default] written=%zu "
                     "expected=2\n",
                     rx[0].bytes_transferred);
        return 11;
      }
    }

    {
      io.restart();
      other.restart();
      std::array<char, 4> storage{};
      std::array<recv_desc, 1> rx{};
      rx[0].buffers = asio::buffer(storage);
      outcome_rec rec;
      bool initiate_marked = true;
      view.async_recvmmsg_from_some(
          rx, asio::bind_immediate_executor(
                  other.get_executor(),
                  make_handler(rec, io, other, &initiate_marked)));
      initiate_marked = false;
      const int calls_after_initiate = rec.calls;
      asio::post(io, [&] {
        sender.send_to(asio::buffer(payload), receiver.local_endpoint());
      });
      drive_until_done(rec, io, other, 1);
      // Suspended completion must use the normal associated executor (io),
      // not the immediate executor, even when an immediate executor is bound.
      if (!report("suspended-then-completed", true, calls_after_initiate, rec,
                  asio::error_code(), 1, false))
        return 12;
      if (rx[0].bytes_transferred != 2) {
        std::fprintf(stderr,
                     "T10 [suspended-then-completed explicit] written=%zu "
                     "expected=2\n",
                     rx[0].bytes_transferred);
        return 13;
      }
    }
  }

  return 0;
}

// T11 (FL04 + FX06 follow-up): bind_executor(strand) with move-only handler
// and bind_allocator to observe the real op allocation, release-before-callback
// and teardown reclamation across success / cancellation / destruction.
//
// Each group keeps the allocation log, signal, descriptors, callback record
// and destructor counter in the outer scope; the inner scope builds only the
// io_context, sockets, strand and handlers. The target op is locked by its
// typed event (win_iocp_mmsg_op / reactive_mmsg_op) and its sequence number.
int run_t11() {
  using mmsg_test::allocation_log;
  using mmsg_test::tracking_allocator;

  // Validator self-check: bad synthetic samples must be rejected before the
  // real groups run.
  if (!mmsg_test::allocation_log_self_check()) {
    std::fprintf(stderr,
                 "T11 self-check: allocation_log_self_check rejected a bad "
                 "sample (expected true)\n");
    return 40;
  }

  const udp::endpoint loopback(asio::ip::address_v4::loopback(), 0);
  const std::array<char, 2> payload{'s', 't'};

  // Exclusive resource owned only by the move-only handler; the destructor
  // counter increments exactly once when the last owner dies.
  struct tracked_resource {
    int* dtor_count;
    explicit tracked_resource(int* c) : dtor_count(c) {}
    tracked_resource(tracked_resource&& o) noexcept : dtor_count(o.dtor_count) {
      o.dtor_count = nullptr;
    }
    tracked_resource& operator=(tracked_resource&&) = delete;
    tracked_resource(const tracked_resource&) = delete;
    tracked_resource& operator=(const tracked_resource&) = delete;
    ~tracked_resource() {
      if (dtor_count)
        ++*dtor_count;
    }
  };

  struct move_only {
    int* calls;
    bool* on_strand;
    asio::error_code* out_ec;
    std::size_t* out_n;
    std::size_t* alloc_seq;
    bool* alloc_freed_at_call;
    allocation_log* log;
    asio::strand<asio::io_context::executor_type> strand;
    tracked_resource resource;
    move_only(int* c, bool* os, asio::error_code* ec, std::size_t* n,
              std::size_t* seq, bool* freed, allocation_log* l,
              asio::strand<asio::io_context::executor_type> s, int* dtor)
        : calls(c), on_strand(os), out_ec(ec), out_n(n), alloc_seq(seq),
          alloc_freed_at_call(freed), log(l), strand(s), resource(dtor) {}
    move_only(move_only&&) = default;
    move_only& operator=(move_only&&) = delete;
    move_only(const move_only&) = delete;
    move_only& operator=(const move_only&) = delete;

    void operator()(asio::error_code ec, std::size_t n) {
      ++*calls;
      *out_ec = ec;
      *out_n = n;
      *on_strand = strand.running_in_this_thread() != 0;
      if (alloc_seq && alloc_freed_at_call && log && *alloc_seq != 0)
        *alloc_freed_at_call = log->is_freed(*alloc_seq);
    }
  };

  auto dump_log = [](const char* group, const allocation_log& log) {
    std::fprintf(stderr, "T11 [%s] events=%zu alive=%d\n", group,
                 log.events.size(), log.alive);
    for (const auto& e : log.events)
      std::fprintf(stderr,
                   "T11 [%s]   seq=%zu bytes=%zu target=%d freed=%d type=%s\n",
                   group, e.seq, e.bytes, e.target ? 1 : 0, e.freed ? 1 : 0,
                   e.type_name);
  };

  // ---- 1. pre-queued success ----
  {
    allocation_log log;
    std::array<char, 8> storage{};
    std::array<recv_desc, 1> rx{};
    rx[0].buffers = asio::buffer(storage);
    int calls = 0;
    bool on_strand = false;
    asio::error_code out_ec;
    std::size_t out_n = 0;
    std::size_t alloc_seq = 0;
    bool alloc_freed = false;
    int dtor_count = 0;
    bool target_alive_after_start = false;

    {
      asio::io_context io;
      socket_t sender(io, loopback);
      socket_t receiver(io, loopback);
      udp_mmsg_view view(receiver);
      auto strand = asio::make_strand(io);
      sender.send_to(asio::buffer(payload), receiver.local_endpoint());

      auto handler = asio::bind_allocator(
          tracking_allocator<char>{&log},
          asio::bind_executor(
              strand, move_only(&calls, &on_strand, &out_ec, &out_n,
                                &alloc_seq, &alloc_freed, &log, strand,
                                &dtor_count)));
      const std::size_t before = log.next_seq_number();
      view.async_recvmmsg_from_some(rx, handler);
      if (!log.unique_target_since(before, alloc_seq)) {
        std::fprintf(stderr,
                     "T11 [success] expected exactly one target op "
                     "allocation after seq %zu\n",
                     before);
        dump_log("success", log);
        return 10;
      }
      target_alive_after_start = !log.is_freed(alloc_seq);
      if (!target_alive_after_start) {
        std::fprintf(stderr, "T11 [success] target seq=%zu already freed\n",
                     alloc_seq);
        return 14;
      }
      if (calls != 0) {
        std::fprintf(stderr,
                     "T11 [success] callback ran before run (calls=%d)\n",
                     calls);
        return 15;
      }
      io.run();
    }
    const bool target_freed_after_scope = log.is_freed(alloc_seq);
    std::fprintf(stderr,
                 "T11 [success] target_seq=%zu freed_at_callback=%d "
                 "freed_after_scope=%d dtor_count=%d calls=%d on_strand=%d "
                 "ec=%s n=%zu alive=%d\n",
                 alloc_seq, alloc_freed ? 1 : 0,
                 target_freed_after_scope ? 1 : 0, dtor_count, calls,
                 on_strand ? 1 : 0, mmsg_test::ec_text(out_ec).c_str(), out_n,
                 log.alive);
    dump_log("success", log);
    if (calls != 1 || !on_strand || out_ec || out_n != 1) {
      std::fprintf(stderr,
                   "T11 [success] expected calls=1 on_strand=1 ec=ok n=1; "
                   "got calls=%d on_strand=%d ec=%s n=%zu\n",
                   calls, on_strand ? 1 : 0,
                   mmsg_test::ec_text(out_ec).c_str(), out_n);
      return 1;
    }
    if (!alloc_freed) {
      std::fprintf(stderr,
                   "T11 [success] target seq=%zu was not freed when the "
                   "callback ran\n",
                   alloc_seq);
      return 11;
    }
    if (!target_freed_after_scope || dtor_count != 1) {
      std::fprintf(stderr,
                   "T11 [success] expected target freed and dtor_count==1; "
                   "freed_after_scope=%d dtor_count=%d\n",
                   target_freed_after_scope ? 1 : 0, dtor_count);
      return 12;
    }
    if (!log.balanced()) {
      std::fprintf(stderr, "T11 [success] unbalanced allocations alive=%d\n",
                   log.alive);
      return 13;
    }
  }

  // ---- 2. empty read then signal cancellation ----
  {
    allocation_log log;
    asio::cancellation_signal sig;
    std::array<char, 8> storage{};
    std::array<recv_desc, 1> rx{};
    rx[0].buffers = asio::buffer(storage);
    int calls = 0;
    bool on_strand = false;
    asio::error_code out_ec;
    std::size_t out_n = 0;
    std::size_t alloc_seq = 0;
    bool alloc_freed = false;
    int dtor_count = 0;

    {
      asio::io_context io;
      socket_t receiver(io, loopback);
      udp_mmsg_view view(receiver);
      auto strand = asio::make_strand(io);

      auto handler = asio::bind_cancellation_slot(
          sig.slot(),
          asio::bind_allocator(
              tracking_allocator<char>{&log},
              asio::bind_executor(
                  strand, move_only(&calls, &on_strand, &out_ec, &out_n,
                                    &alloc_seq, &alloc_freed, &log, strand,
                                    &dtor_count))));
      const std::size_t before = log.next_seq_number();
      view.async_recvmmsg_from_some(rx, handler);
      if (!log.unique_target_since(before, alloc_seq)) {
        std::fprintf(stderr,
                     "T11 [cancel] expected exactly one target op allocation "
                     "after seq %zu\n",
                     before);
        dump_log("cancel", log);
        return 20;
      }
      if (log.is_freed(alloc_seq)) {
        std::fprintf(stderr,
                     "T11 [cancel] target seq=%zu freed before cancel\n",
                     alloc_seq);
        return 26;
      }
      sig.emit(asio::cancellation_type::terminal);
      io.run();
    }
    const bool target_freed_after_scope = log.is_freed(alloc_seq);
    std::fprintf(stderr,
                 "T11 [cancel] target_seq=%zu freed_at_callback=%d "
                 "freed_after_scope=%d dtor_count=%d calls=%d on_strand=%d "
                 "ec=%s n=%zu alive=%d\n",
                 alloc_seq, alloc_freed ? 1 : 0,
                 target_freed_after_scope ? 1 : 0, dtor_count, calls,
                 on_strand ? 1 : 0, mmsg_test::ec_text(out_ec).c_str(), out_n,
                 log.alive);
    dump_log("cancel", log);
    if (calls != 1 || !on_strand) {
      std::fprintf(stderr,
                   "T11 [cancel] expected calls=1 on_strand=1; got calls=%d "
                   "on_strand=%d\n",
                   calls, on_strand ? 1 : 0);
      return 2;
    }
    if (out_ec != asio::error::operation_aborted || out_n != 0) {
      std::fprintf(stderr,
                   "T11 [cancel] expected (operation_aborted,0); got (%s,%zu)\n",
                   mmsg_test::ec_text(out_ec).c_str(), out_n);
      return 21;
    }
    if (!alloc_freed) {
      std::fprintf(stderr,
                   "T11 [cancel] target seq=%zu was not freed when the "
                   "callback ran\n",
                   alloc_seq);
      return 23;
    }
    if (!target_freed_after_scope || dtor_count != 1) {
      std::fprintf(stderr,
                   "T11 [cancel] expected target freed and dtor_count==1; "
                   "freed_after_scope=%d dtor_count=%d\n",
                   target_freed_after_scope ? 1 : 0, dtor_count);
      return 24;
    }
    if (!log.balanced()) {
      std::fprintf(stderr, "T11 [cancel] unbalanced allocations alive=%d\n",
                   log.alive);
      return 22;
    }
  }

  // ---- 3. empty read then destroy the context (abandon) ----
  // FL04-R2: storage and rx live OUTSIDE the inner scope that owns io, so
  // they outlive the context destruction (no borrowed-object lifetime issue).
  // Three metadata fields get non-zero sentinels and a full snapshot; after
  // abandon the complete endpoint, bytes and flags must be unchanged.
  {
    struct recv_snapshot {
      std::size_t bytes = 0;
      asio::socket_base::message_flags flags = 0;
      udp::endpoint source{};
    };
    auto snapshot_of = [](const recv_desc& d) {
      recv_snapshot s;
      s.bytes = d.bytes_transferred;
      s.flags = d.flags;
      s.source = d.source;
      return s;
    };
    auto snapshot_equal = [](const recv_snapshot& a, const recv_snapshot& b) {
      return a.bytes == b.bytes && a.flags == b.flags &&
             a.source == b.source;
    };
    auto snapshot_ok = [&](const recv_snapshot& now,
                           const recv_snapshot& expected) {
      return snapshot_equal(now, expected);
    };
    auto dump_snapshot = [](const char* tag, const recv_snapshot& s) {
      std::fprintf(stderr,
                   "T11 [destroy] %s bytes=%zu flags=%d source=%u:%u\n", tag,
                   s.bytes, static_cast<int>(s.flags),
                   s.source.address().to_v4().to_uint(), s.source.port());
    };

    // Snapshot validator self-check: each of the three fields changed alone
    // must be rejected (and the identical copy accepted).
    {
      recv_snapshot base;
      base.bytes = 777;
      base.flags = 55;
      base.source = udp::endpoint(asio::ip::address_v4::loopback(), 9999);
      if (!snapshot_ok(base, base)) {
        std::fprintf(stderr,
                     "T11 [destroy-selfcheck] identical snapshot rejected\n");
        return 34;
      }
      recv_snapshot bad_bytes = base;
      bad_bytes.bytes += 1;
      if (snapshot_ok(bad_bytes, base)) {
        std::fprintf(stderr,
                     "T11 [destroy-selfcheck] bytes-changed snapshot accepted "
                     "(expected reject)\n");
        return 35;
      }
      recv_snapshot bad_flags = base;
      bad_flags.flags =
          static_cast<asio::socket_base::message_flags>(base.flags + 1);
      if (snapshot_ok(bad_flags, base)) {
        std::fprintf(stderr,
                     "T11 [destroy-selfcheck] flags-changed snapshot accepted "
                     "(expected reject)\n");
        return 35;
      }
      recv_snapshot bad_source = base;
      bad_source.source = udp::endpoint(asio::ip::address_v4::loopback(), 9998);
      if (snapshot_ok(bad_source, base)) {
        std::fprintf(stderr,
                     "T11 [destroy-selfcheck] source-changed snapshot accepted "
                     "(expected reject)\n");
        return 35;
      }
    }

    allocation_log log;
    asio::error_code out_ec;
    std::size_t out_n = 0;
    int calls = 0;
    bool on_strand = false;
    std::size_t alloc_seq = 0;
    bool alloc_freed = false;
    int dtor_count = 0;
    bool target_alive_at_scope_exit = false;
    std::array<char, 8> storage{};
    std::array<recv_desc, 1> rx{};
    rx[0].buffers = asio::buffer(storage);
    rx[0].bytes_transferred = 777;
    rx[0].flags = 55;
    rx[0].source = udp::endpoint(asio::ip::address_v4::loopback(), 9999);
    const recv_snapshot before_snapshot = snapshot_of(rx[0]);
    {
      asio::io_context io;
      socket_t receiver(io, loopback);
      udp_mmsg_view view(receiver);
      auto strand = asio::make_strand(io);
      auto handler = asio::bind_allocator(
          tracking_allocator<char>{&log},
          asio::bind_executor(
              strand, move_only(&calls, &on_strand, &out_ec, &out_n,
                                &alloc_seq, &alloc_freed, &log, strand,
                                &dtor_count)));
      const std::size_t before = log.next_seq_number();
      view.async_recvmmsg_from_some(rx, handler);
      if (!log.unique_target_since(before, alloc_seq)) {
        std::fprintf(stderr,
                     "T11 [destroy] expected exactly one target op allocation "
                     "after seq %zu\n",
                     before);
        dump_log("destroy", log);
        return 30;
      }
      target_alive_at_scope_exit = !log.is_freed(alloc_seq);
      if (!target_alive_at_scope_exit) {
        std::fprintf(stderr,
                     "T11 [destroy] expected target seq=%zu alive at scope "
                     "exit; got freed\n",
                     alloc_seq);
        return 37;
      }
      if (dtor_count != 0) {
        std::fprintf(stderr,
                     "T11 [destroy] resource destroyed early at scope exit: "
                     "dtor_count=%d expected 0\n",
                     dtor_count);
        return 38;
      }
      if (calls != 0) {
        std::fprintf(stderr,
                     "T11 [destroy] callback ran before destroy (calls=%d)\n",
                     calls);
        return 36;
      }
    }
    const bool target_freed_after_scope = log.is_freed(alloc_seq);
    const recv_snapshot after_snapshot = snapshot_of(rx[0]);
    std::fprintf(stderr,
                 "T11 [destroy] target_seq=%zu alive_at_scope_exit=%d "
                 "freed_after_scope=%d dtor_count=%d calls=%d ec=%s n=%zu "
                 "alive=%d\n",
                 alloc_seq, target_alive_at_scope_exit ? 1 : 0,
                 target_freed_after_scope ? 1 : 0, dtor_count, calls,
                 mmsg_test::ec_text(out_ec).c_str(), out_n, log.alive);
    dump_snapshot("before", before_snapshot);
    dump_snapshot("after", after_snapshot);
    dump_log("destroy", log);
    if (calls != 0) {
      std::fprintf(stderr,
                   "T11 [destroy] abandon must not call back; calls=%d\n",
                   calls);
      return 3;
    }
    if (!target_freed_after_scope || dtor_count != 1) {
      std::fprintf(stderr,
                   "T11 [destroy] expected target freed and dtor_count==1; "
                   "freed_after_scope=%d dtor_count=%d\n",
                   target_freed_after_scope ? 1 : 0, dtor_count);
      return 31;
    }
    if (!log.balanced()) {
      std::fprintf(stderr, "T11 [destroy] unbalanced allocations alive=%d\n",
                   log.alive);
      return 32;
    }
    if (!snapshot_ok(after_snapshot, before_snapshot)) {
      std::fprintf(stderr,
                   "T11 [destroy] metadata changed across abandon (expected "
                   "unchanged)\n");
      dump_snapshot("expected", before_snapshot);
      dump_snapshot("actual", after_snapshot);
      return 39;
    }
    if (out_ec || out_n != 0) {
      std::fprintf(stderr,
                   "T11 [destroy] abandon must not write results; got (%s,%zu)\n",
                   mmsg_test::ec_text(out_ec).c_str(), out_n);
      return 33;
    }
  }

  // ---- control: without the bound allocator the tracking log stays empty ----
  {
    allocation_log log;
    asio::io_context io;
    socket_t sender(io, loopback);
    socket_t receiver(io, loopback);
    udp_mmsg_view view(receiver);
    sender.send_to(asio::buffer(payload), receiver.local_endpoint());
    std::array<char, 8> storage{};
    std::array<recv_desc, 1> rx{};
    rx[0].buffers = asio::buffer(storage);
    int calls = 0;
    view.async_recvmmsg_from_some(
        rx, [&](asio::error_code, std::size_t) { ++calls; });
    io.run();
    if (calls != 1) {
      std::fprintf(stderr, "T11 [control] expected 1 callback, got %d\n",
                   calls);
      return 4;
    }
    if (!log.events.empty()) {
      std::fprintf(stderr,
                   "T11 [control] unbound allocator was observed by this log "
                   "(events=%zu)\n",
                   log.events.size());
      return 5;
    }
  }

  return 0;
}

} // namespace

int main(int argc, char** argv) {
  if (argc != 2)
    return 2;
  const std::string_view id(argv[1]);
  if (id == "T01")
    return run_t01();
  if (id == "T02")
    return run_t02();
  if (id == "T03")
    return run_t03();
  if (id == "T04")
    return run_t04();
  if (id == "T05")
    return run_t05();
  if (id == "T06")
    return run_t06();
  if (id == "T07")
    return run_t07();
  if (id == "T08")
    return run_t08();
  if (id == "T09")
    return run_t09();
  if (id == "T10")
    return run_t10();
  if (id == "T11")
    return run_t11();
  return 1;
}
