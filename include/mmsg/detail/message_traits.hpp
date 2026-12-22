#ifndef ASIO_MMSG_DETAIL_MESSAGE_TRAITS_HPP
#define ASIO_MMSG_DETAIL_MESSAGE_TRAITS_HPP

#include <mmsg/mmsg_types.hpp>
#include <asio/buffer.hpp>
#include <ranges>
#include <type_traits>

namespace asio::mmsg::detail {

enum class kind { send_to, recv_from, send, recv };

template <kind K>
inline constexpr bool is_receive_v = (K == kind::recv_from || K == kind::recv);

template <kind K>
inline constexpr bool has_address_v = (K == kind::send_to || K == kind::recv_from);

// Primary template intentionally has no definition: only the four descriptor
// types below are recognized.
template <class M, class = void>
struct message_traits;

template <class EP, class B>
struct message_traits<
    send_to_message<EP, B>,
    std::enable_if_t<asio::is_const_buffer_sequence<B>::value>> {
  static constexpr kind operation = kind::send_to;
  using endpoint_type = EP;
  using buffers_type = B;
};

template <class EP, class B>
struct message_traits<
    recv_from_message<EP, B>,
    std::enable_if_t<asio::is_mutable_buffer_sequence<B>::value>> {
  static constexpr kind operation = kind::recv_from;
  using endpoint_type = EP;
  using buffers_type = B;
};

template <class B>
struct message_traits<
    send_message<B>,
    std::enable_if_t<asio::is_const_buffer_sequence<B>::value>> {
  static constexpr kind operation = kind::send;
  using endpoint_type = void;
  using buffers_type = B;
};

template <class B>
struct message_traits<
    recv_message<B>,
    std::enable_if_t<asio::is_mutable_buffer_sequence<B>::value>> {
  static constexpr kind operation = kind::recv;
  using endpoint_type = void;
  using buffers_type = B;
};

// Element-level match: non-volatile, traits defined, same kind, endpoint type
// matches P when the kind carries an address, and the buffer direction is the
// one required by the kind.
template <class E>
concept has_message_traits = requires { message_traits<E>::operation; };

template <kind K, class P, class E>
concept message_element =
    !std::is_volatile_v<E> && has_message_traits<E> &&
    (message_traits<E>::operation == K) &&
    (has_address_v<K>
         ? std::is_same_v<typename message_traits<E>::endpoint_type,
                          typename P::endpoint>
         : std::is_void_v<typename message_traits<E>::endpoint_type>) &&
    (is_receive_v<K>
         ? asio::is_mutable_buffer_sequence<
               typename message_traits<E>::buffers_type>::value
         : asio::is_const_buffer_sequence<
               typename message_traits<E>::buffers_type>::value);

template <kind K, class P, class R>
concept message_range =
    mutable_message_range<R> &&
    !std::is_volatile_v<std::remove_reference_t<
        std::ranges::range_reference_t<R>>> &&
    message_element<K, P, std::remove_cvref_t<
                               std::ranges::range_reference_t<R>>>;

template <kind K, class P, class R>
  requires message_range<K, P, R>
auto to_span(R&& r) noexcept {
  using M = std::remove_reference_t<std::ranges::range_reference_t<R>>;
  return std::span<M>(std::ranges::data(r),
                      static_cast<std::size_t>(std::ranges::size(r)));
}

} // namespace asio::mmsg::detail

#endif
