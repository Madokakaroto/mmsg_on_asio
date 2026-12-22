#ifndef ASIO_MMSG_DETAIL_SMALL_MMSG_LIST_HPP
#define ASIO_MMSG_DETAIL_SMALL_MMSG_LIST_HPP

#include <mmsg/detail/config.hpp>
#include <asio/detail/socket_types.hpp>
#include <array>
#include <cstddef>
#include <memory>

namespace asio::mmsg::detail {

// Inline-or-heap array used only for native PODs and result values.
// Copy and move are disabled so pointers into it never silently dangle.
template <class T, std::size_t Inline>
class small_array {
public:
  small_array() = default;
  small_array(const small_array&) = delete;
  small_array& operator=(const small_array&) = delete;
  small_array(small_array&&) = delete;
  small_array& operator=(small_array&&) = delete;

  // Discards the old contents; allocates exactly n items when n > Inline,
  // otherwise releases any heap allocation.
  void reset(std::size_t n) {
    if (n > Inline) {
      heap_ = std::make_unique<T[]>(n);
    } else {
      heap_.reset();
    }
    size_ = n;
  }

  T* data() noexcept { return heap_ ? heap_.get() : local_.data(); }
  const T* data() const noexcept { return heap_ ? heap_.get() : local_.data(); }

  T& operator[](std::size_t i) noexcept { return data()[i]; }
  const T& operator[](std::size_t i) const noexcept { return data()[i]; }

  std::size_t size() const noexcept { return size_; }
  bool uses_heap() const noexcept { return heap_ != nullptr; }

private:
  std::array<T, Inline> local_{};
  std::unique_ptr<T[]> heap_;
  std::size_t size_ = 0;
};

#if defined(ASIO_MMSG_BACKEND_IOCP)
using native_buffer = ::WSABUF;
#else
using native_buffer = ::iovec;
#endif

inline constexpr std::size_t inline_batch_size = 32;
inline constexpr std::size_t inline_iov_size = 64;

// Where each message's native buffers start and how many there are.
struct slot_layout {
  std::size_t offset = 0;
  std::size_t segments = 0;
  std::size_t capacity = 0;
};

// Native system-call arrays for one batch round. POSIX keeps a contiguous
// mmsghdr array; Windows uses its own WSABUF type without inventing an ABI.
class small_mmsg_list {
public:
  small_array<slot_layout, inline_batch_size> layout;
  small_array<native_buffer, inline_iov_size> buffers;
#if defined(ASIO_MMSG_BACKEND_REACTIVE)
  small_array<::mmsghdr, inline_batch_size> headers;
#endif

  void reset_slots(std::size_t n) {
    layout.reset(n);
#if defined(ASIO_MMSG_BACKEND_REACTIVE)
    headers.reset(n);
#endif
  }

  void reset_buffers(std::size_t total) { buffers.reset(total); }

  native_buffer* first(std::size_t i) noexcept {
    return buffers.data() + layout[i].offset;
  }
  const native_buffer* first(std::size_t i) const noexcept {
    return buffers.data() + layout[i].offset;
  }
};

} // namespace asio::mmsg::detail

#endif
