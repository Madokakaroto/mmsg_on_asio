#include <mmsg/mmsg.hpp>
#include <asio/as_tuple.hpp>
#include <asio/buffer.hpp>
#include <asio/co_spawn.hpp>
#include <asio/completion_condition.hpp>
#include <asio/deferred.hpp>
#include <asio/error.hpp>
#include <asio/io_context.hpp>
#include <asio/ip/udp.hpp>
#include <asio/system_error.hpp>
#include <asio/use_awaitable.hpp>
#include <array>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <iostream>
#include <memory>
#include <span>
#include <string_view>
#include <type_traits>
#include <utility>

namespace {

using asio::ip::udp;
using asio::mmsg::udp_mmsg_view;
using asio::mmsg::detail::kind;

constexpr auto high_bit = std::uint64_t{1} << 32;
constexpr auto negative_high_bit = -std::int64_t{4294967296};
constexpr std::string_view tag = "tag";
constexpr std::string_view second_tag = "end";
constexpr std::array tags{tag, second_tag};
constexpr std::string_view sentinel_payload = "---";
constexpr std::size_t sentinel_bytes = 91;
constexpr asio::socket_base::message_flags sentinel_flags = 17;
const udp::endpoint loopback(asio::ip::address_v4::loopback(), 0);
const udp::endpoint sentinel_source(asio::ip::address_v4::loopback(), 1);

template <kind K>
struct fixture {
  static constexpr bool receives = asio::mmsg::detail::is_receive_v<K>;
  static constexpr bool connected = !asio::mmsg::detail::has_address_v<K>;
  using message = std::conditional_t<K == kind::send_to,
      asio::mmsg::send_to_message<udp::endpoint>,
      std::conditional_t<K == kind::recv_from,
          asio::mmsg::recv_from_message<udp::endpoint>,
          std::conditional_t<K == kind::send,
              asio::mmsg::send_message<>, asio::mmsg::recv_message<>>>>;

  explicit fixture(std::string_view scenario, std::size_t count = 1)
      : scenario(scenario), messages(descriptors.data(), count) {
    if constexpr (connected) {
      sender.connect(receiver.local_endpoint());
      receiver.connect(source);
    }
    receiver.non_blocking(true);

    for (std::size_t i = 0; i < messages.size(); ++i) {
      auto& msg = messages[i];
      msg.bytes_transferred = sentinel_bytes;
      if constexpr (receives) {
        storage[i].fill('-');
        msg.buffers = asio::buffer(storage[i]);
        msg.flags = sentinel_flags;
      } else {
        msg.buffers = asio::buffer(tags[i]);
      }
      if constexpr (K == kind::recv_from)
        msg.source = sentinel_source;
      if constexpr (K == kind::send_to)
        msg.destination = receiver.local_endpoint();
    }
  }

  udp::socket& socket() { return receives ? receiver : sender; }

  bool prepare_receive() {
    if constexpr (receives) {
      for (std::size_t i = 0; i < messages.size(); ++i) {
        asio::error_code ec;
        const auto buffer = asio::buffer(tags[i]);
        const auto n = connected
            ? sender.send(buffer, 0, ec)
            : sender.send_to(buffer, receiver.local_endpoint(), 0, ec);
        if (!check_result("queue receive input", ec, n, {}, tags[i].size()))
          return false;
      }
    }
    return true;
  }

  bool check_untouched(std::size_t i = 0) const {
    const auto& msg = messages[i];
    if (!check("untouched bytes_transferred", msg.bytes_transferred,
               sentinel_bytes))
      return false;
    if constexpr (receives) {
      if (!check("untouched flags", msg.flags, sentinel_flags) ||
          !check("untouched payload", payload(i), sentinel_payload))
        return false;
    }
    if constexpr (K == kind::recv_from)
      return check("untouched source", msg.source, sentinel_source);
    else
      return true;
  }

  bool check_rejection() {
    return check_untouched() &&
           check_queue(receives ? tag : std::string_view{});
  }

  bool check_success() {
    const auto& msg = messages.front();
    if (!check("bytes_transferred", msg.bytes_transferred, tag.size()))
      return false;
    if constexpr (receives) {
      if (!check("receive flags", msg.flags, 0) ||
          !check("received payload", payload(0), tag))
        return false;
    }
    if constexpr (K == kind::recv_from) {
      if (!check("receive source", msg.source, source))
        return false;
    }
    if (messages.size() == 2 && !check_untouched(1))
      return false;
    if constexpr (!receives)
      return check_queue(tag);
    else
      return check_queue(messages.size() == 2 ? second_tag : std::string_view{});
  }

  bool check_result(std::string_view operation, const asio::error_code& ec,
                    std::size_t count, const asio::error_code& expected_ec,
                    std::size_t expected_count) const {
    const bool matches_error = expected_ec ? ec == expected_ec : !ec;
    if (matches_error && count == expected_count)
      return true;
    diagnostic() << operation << " expected (" << expected_ec << ", "
                 << expected_count << "), got (" << ec << ", " << count
                 << ")\n";
    return false;
  }

  template <class T>
  bool check(std::string_view field, const T& actual, const T& expected) const {
    if (actual == expected)
      return true;
    diagnostic() << field << " expected " << expected << ", got " << actual
                 << '\n';
    return false;
  }

  std::string_view scenario;
  asio::io_context io;
  udp::socket sender{io, loopback};
  udp::socket receiver{io, loopback};
  const udp::endpoint source = sender.local_endpoint();
  std::array<std::array<char, tag.size()>, tags.size()> storage{};
  std::array<message, tags.size()> descriptors{};
  std::span<message> messages;

private:
  std::ostream& diagnostic() const {
    constexpr auto direction =
        K == kind::send_to ? "send_to" : K == kind::recv_from ? "recv_from" :
        K == kind::send ? "send" : "recv";
    return std::cerr << "flags [" << direction << ", " << scenario << "] ";
  }

  std::string_view payload(std::size_t i) const {
    return {storage[i].data(), storage[i].size()};
  }

  bool check_queue(std::string_view expected_payload) {
    std::array<char, 8> packet{};
    udp::endpoint peer;
    asio::error_code ec;
    const auto read = [&] {
      if constexpr (connected)
        return receiver.receive(asio::buffer(packet), 0, ec);
      else
        return receiver.receive_from(asio::buffer(packet), peer, 0, ec);
    };
    if (!expected_payload.empty()) {
      const auto n = read();
      if (!check_result("queued datagram", ec, n, {}, expected_payload.size()) ||
          !check("queued payload", std::string_view(packet.data(), n),
                 expected_payload))
        return false;
      if constexpr (!connected) {
        if (!check("queued source", peer, source))
          return false;
      }
    }
    const auto n = read();
    return check_result("empty queue", ec, n, asio::error::would_block, 0);
  }
};

template <kind K, class... Args>
std::size_t view_sync(fixture<K>& f, Args&&... args) {
  udp_mmsg_view view(f.socket());
  if constexpr (K == kind::send_to)
    return view.sendmmsg_to_some(f.messages, std::forward<Args>(args)...);
  else if constexpr (K == kind::recv_from)
    return view.recvmmsg_from_some(f.messages, std::forward<Args>(args)...);
  else if constexpr (K == kind::send)
    return view.sendmmsg_some(f.messages, std::forward<Args>(args)...);
  else
    return view.recvmmsg_some(f.messages, std::forward<Args>(args)...);
}

template <kind K, bool Throwing, class F>
bool check_view_sync(std::string_view scenario, F flags,
                     const asio::error_code& expected) {
  fixture<K> f(scenario);
  if (!f.prepare_receive())
    return false;

  asio::error_code ec;
  std::size_t count = 0;
  if constexpr (Throwing) {
    try {
      count = view_sync(f, flags);
    } catch (const asio::system_error& e) {
      ec = e.code();
    }
  } else {
    count = view_sync(f, flags, ec);
  }

  return f.check_result("sync result", ec, count, expected, expected ? 0u : 1u) &&
         (expected ? f.check_rejection() : f.check_success());
}

template <kind K>
bool run_view_sync() {
  const asio::error_code invalid = asio::error::invalid_argument;
  return check_view_sync<K, false>("view sync ec, 2^32", high_bit, invalid) &&
         check_view_sync<K, false>("view sync ec, -2^32", negative_high_bit,
                                   invalid) &&
         check_view_sync<K, true>("view sync throw, 2^32", high_bit, invalid) &&
         check_view_sync<K, true>("view sync throw, -2^32", negative_high_bit,
                                  invalid) &&
         check_view_sync<K, false>("view sync ec, 0ULL", 0ULL, {}) &&
         check_view_sync<K, true>("view sync throw, 0ULL", 0ULL, {});
}

template <kind K, class... Args>
decltype(auto) view_async(fixture<K>& f, Args&&... args) {
  udp_mmsg_view view(f.socket());
  if constexpr (K == kind::send_to)
    return view.async_sendmmsg_to_some(f.messages, std::forward<Args>(args)...);
  else if constexpr (K == kind::recv_from)
    return view.async_recvmmsg_from_some(f.messages, std::forward<Args>(args)...);
  else if constexpr (K == kind::send)
    return view.async_sendmmsg_some(f.messages, std::forward<Args>(args)...);
  else
    return view.async_recvmmsg_some(f.messages, std::forward<Args>(args)...);
}

struct completion {
  auto handler() {
    return [this](asio::error_code error, std::size_t transferred) {
      ++calls;
      ec = error;
      count = transferred;
    };
  }

  int calls = 0;
  asio::error_code ec;
  std::size_t count = 0;
};

template <kind K>
bool finish_callback(fixture<K>& f, completion& result,
                     const asio::error_code& expected) {
  if (!f.check("callbacks in initiating stack", result.calls, 0))
    return false;
  f.io.run();
  return f.check("callbacks after io.run", result.calls, 1) &&
         f.check_result("async result", result.ec, result.count, expected,
                        expected ? 0u : 1u) &&
         (expected ? f.check_rejection() : f.check_success());
}

template <kind K, class Start>
bool check_view_async(std::string_view scenario,
                      const asio::error_code& expected, Start start) {
  completion result;
  fixture<K> f(scenario);
  if (!f.prepare_receive() || !start(f, result))
    return false;
  return finish_callback(f, result, expected);
}

template <kind K>
bool run_view_async() {
  const asio::error_code invalid = asio::error::invalid_argument;
  return check_view_async<K>("view async callback, 2^32", invalid,
      [](fixture<K>& f, completion& result) {
        view_async(f, high_bit, result.handler());
        return true;
      }) &&
      check_view_async<K>("view async deferred, -2^32", invalid,
      [](fixture<K>& f, completion& result) {
        auto operation = view_async(f, negative_high_bit, asio::deferred);
        if (!f.check("handlers dispatched before deferred start", f.io.poll(),
                     std::size_t{0}) || !f.check_untouched())
          return false;
        f.io.restart();
        std::move(operation)(result.handler());
        return true;
      }) &&
      check_view_async<K>("view async default token, 0ULL", {},
      [](fixture<K>& f, completion& result) {
        auto operation = view_async(f, 0ULL);
        std::move(operation)(result.handler());
        return true;
      }) &&
      check_view_async<K>("view async without flags, move-only handler", {},
      [](fixture<K>& f, completion& result) {
        view_async(f, [handler = std::make_unique<decltype(result.handler())>(
                           result.handler())](asio::error_code ec,
                                              std::size_t count) {
          (*handler)(ec, count);
        });
        return true;
      });
}

template <kind K, class... Args>
std::size_t composed_sync(fixture<K>& f, Args&&... args) {
  udp_mmsg_view view(f.socket());
  if constexpr (K == kind::send_to)
    return asio::sendmmsg_to(view, f.messages, std::forward<Args>(args)...);
  else if constexpr (K == kind::recv_from)
    return asio::recvmmsg_from(view, f.messages, std::forward<Args>(args)...);
  else if constexpr (K == kind::send)
    return asio::sendmmsg(view, f.messages, std::forward<Args>(args)...);
  else
    return asio::recvmmsg(view, f.messages, std::forward<Args>(args)...);
}

template <kind K, class... Args>
decltype(auto) composed_async(fixture<K>& f, Args&&... args) {
  udp_mmsg_view view(f.socket());
  if constexpr (K == kind::send_to)
    return asio::mmsg::async_sendmmsg_to(
        view, f.messages, std::forward<Args>(args)...);
  else if constexpr (K == kind::recv_from)
    return asio::mmsg::async_recvmmsg_from(
        view, f.messages, std::forward<Args>(args)...);
  else if constexpr (K == kind::send)
    return asio::mmsg::async_sendmmsg(
        view, f.messages, std::forward<Args>(args)...);
  else
    return asio::mmsg::async_recvmmsg(
        view, f.messages, std::forward<Args>(args)...);
}

struct counting_condition {
  int& calls;

  std::size_t operator()(const asio::error_code&, std::size_t) const {
    ++calls;
    return 1;
  }
};

template <kind K, bool Throwing, bool WithCondition, class F>
bool check_composed_sync_rejection(std::string_view scenario, F flags) {
  fixture<K> f(scenario);
  if (!f.prepare_receive())
    return false;

  int condition_calls = 0;
  const auto invoke = [&](auto&... ec) {
    if constexpr (WithCondition)
      return composed_sync(f, flags, counting_condition{condition_calls}, ec...);
    else
      return composed_sync(f, flags, ec...);
  };
  asio::error_code ec;
  std::size_t count = 0;
  if constexpr (Throwing) {
    try {
      count = invoke();
    } catch (const asio::system_error& e) {
      ec = e.code();
    }
  } else {
    count = invoke(ec);
  }

  return f.check_result("composed result", ec, count,
                        asio::error::invalid_argument, 0) &&
         f.check("completion condition calls", condition_calls, 0) &&
         f.check_rejection();
}

template <kind K, bool WithCondition>
bool check_composed_async_rejection(std::string_view scenario) {
  completion result;
  int condition_calls = 0;
  fixture<K> f(scenario);
  if (!f.prepare_receive())
    return false;

  if constexpr (WithCondition) {
    composed_async(f, high_bit, counting_condition{condition_calls},
                   result.handler());
  } else {
    composed_async(f, high_bit, result.handler());
  }
  return finish_callback(f, result, asio::error::invalid_argument) &&
         f.check("completion condition calls", condition_calls, 0);
}

template <kind K>
bool check_composed_empty_closed() {
  fixture<K> f("composed flags, empty and closed", 0);
  f.socket().close();
  asio::error_code ec;
  const auto rejected = composed_sync(f, high_bit, ec);
  if (!f.check_result("2^32", ec, rejected, asio::error::invalid_argument, 0))
    return false;
  const auto accepted = composed_sync(f, 0ULL, ec);
  return f.check_result("0ULL", ec, accepted, {}, 0);
}

template <kind K>
bool check_composed_success() {
  {
    fixture<K> f("composed ec, 0ULL");
    if (!f.prepare_receive())
      return false;
    asio::error_code ec;
    const auto count = composed_sync(f, 0ULL, ec);
    if (!f.check_result("composed result", ec, count, {}, 1) ||
        !f.check_success())
      return false;
  }

  fixture<K> f("composed ec, 0ULL and transfer_exactly(1)", 2);
  if (!f.prepare_receive())
    return false;
  asio::error_code ec;
  const auto count = composed_sync(f, 0ULL, asio::transfer_exactly(1), ec);
  return f.check_result("composed result", ec, count, {}, 1) && f.check_success();
}

template <kind K>
asio::awaitable<void> await_composed_rejection(fixture<K>& f,
                                              completion& result) {
  const auto [ec, count] = co_await composed_async(
      f, high_bit, asio::as_tuple(asio::use_awaitable));
  result.handler()(ec, count);
}

template <kind K>
bool check_composed_awaitable() {
  completion result;
  int finished = 0;
  std::exception_ptr error;
  fixture<K> f("composed as_tuple(use_awaitable), 2^32");
  if (!f.prepare_receive())
    return false;
  asio::co_spawn(f.io, await_composed_rejection(f, result),
                 [&](std::exception_ptr e) {
                   ++finished;
                   error = e;
                 });
  f.io.run();
  if (error)
    std::rethrow_exception(error);
  return f.check("co_spawn completions", finished, 1) &&
         f.check("awaited completions", result.calls, 1) &&
         f.check_result("awaited result", result.ec, result.count,
                        asio::error::invalid_argument, 0) &&
         f.check_rejection();
}

template <kind K>
bool run_composed() {
  return check_composed_sync_rejection<K, false, false>(
             "composed ec, 2^32", high_bit) &&
         check_composed_sync_rejection<K, true, false>(
             "composed throw, 2^32", high_bit) &&
         check_composed_sync_rejection<K, false, true>(
             "composed ec and condition, 2^32", high_bit) &&
         check_composed_sync_rejection<K, true, true>(
             "composed throw and condition, 2^32", high_bit) &&
         check_composed_async_rejection<K, false>("composed callback, 2^32") &&
         check_composed_async_rejection<K, true>(
             "composed callback and condition, 2^32") &&
         check_composed_sync_rejection<K, false, false>(
             "composed ec, -2^32", negative_high_bit) &&
         check_composed_empty_closed<K>() && check_composed_success<K>() &&
         check_composed_awaitable<K>();
}

} // namespace

int main(int argc, char* argv[]) {
  const std::string_view mode = argc == 2 ? argv[1] : "";
  try {
    if (mode == "view_sync")
      return run_view_sync<kind::send_to>() && run_view_sync<kind::recv_from>() &&
             run_view_sync<kind::send>() && run_view_sync<kind::recv>() ? 0 : 1;
    if (mode == "view_async")
      return run_view_async<kind::send_to>() &&
             run_view_async<kind::recv_from>() &&
             run_view_async<kind::send>() && run_view_async<kind::recv>()
             ? 0 : 1;
    if (mode == "composed")
      return run_composed<kind::send_to>() && run_composed<kind::recv_from>() &&
             run_composed<kind::send>() && run_composed<kind::recv>() ? 0 : 1;
  } catch (const asio::system_error& e) {
    std::cerr << "flags [" << mode << "] expected socket setup and I/O to "
              << "succeed, got " << e.code() << '\n';
    return 1;
  }
  std::cerr << "expected view_sync, view_async or composed\n";
  return 2;
}
