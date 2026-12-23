# Batched UDP API

Include `<mmsg/mmsg.hpp>`. Construct `asio::mmsg::basic_mmsg_socket_view<asio::ip::udp, E>` from an existing `asio::basic_datagram_socket<asio::ip::udp, E>&`. `asio::mmsg::udp_mmsg_view` is the alias for the default UDP socket executor. The view borrows the socket and exposes its executor via `get_executor()`. Use the original socket for `is_open()`, `native_handle()` and socket configuration.

## Choose an operation

| UDP operation | View member | Composed function | Descriptor in `asio::mmsg` |
| --- | --- | --- | --- |
| Send to a destination per datagram | `sendmmsg_to_some` | `sendmmsg_to` | `send_to_message<Endpoint, ConstBufferSequence>` |
| Receive with a source per datagram | `recvmmsg_from_some` | `recvmmsg_from` | `recv_from_message<Endpoint, MutableBufferSequence>` |
| Send on a connected socket | `sendmmsg_some` | `sendmmsg` | `send_message<ConstBufferSequence>` |
| Receive on a connected socket | `recvmmsg_some` | `recvmmsg` | `recv_message<MutableBufferSequence>` |

Each operation has a synchronous and an `async_` form. A `*_some` member completes when one round makes progress or encounters an error. Composed functions continue over the remaining descriptors according to a completion condition and are callable from either `asio::` or `asio::mmsg::`.

## Build a descriptor range

- Each descriptor's `buffers` field supplies an Asio buffer sequence. Send reads the payload, and receive writes into the supplied storage. The sequence type defaults to `asio::const_buffer` on send and `asio::mutable_buffer` on receive.
- `send_to_message::destination` is an input UDP endpoint. `recv_from_message::source` is an output UDP endpoint.
- `bytes_transferred` is an output on all four descriptors. `flags` is an output on both receive descriptors. Only completed descriptors receive metadata updates.

The range must be writable, contiguous, sized and borrowed. An lvalue `std::array` or `std::vector` of descriptors works, as does a temporary `std::span` over live descriptors. A temporary owning container is rejected. Identify the storage separately from the descriptors when setting up asynchronous operations.

```cpp
using receive_slot = asio::mmsg::recv_from_message<asio::ip::udp::endpoint>;

std::array<char, 1500> storage{};
std::array<receive_slot, 1> batch{{{asio::buffer(storage)}}};
asio::mmsg::udp_mmsg_view view(socket);
asio::error_code ec;
const auto received = view.recvmmsg_from_some(std::span{batch}, ec);
```

## Start the operation

The bracketed arguments below are optional overload parameters.

```text
view.operation_some(range [, flags] [, ec])
view.async_operation_some(range [, flags] [, token])
operation(view, range [, flags] [, condition] [, ec])
async_operation(view, range [, flags] [, condition] [, token])
```

Omitted flags default to zero. Omitted conditions use `asio::transfer_all()`. Synchronous overloads with `asio::error_code&` report the error there and return the completed count. Overloads without it use Asio's throwing error path. Asynchronous completion has signature `void(asio::error_code, std::size_t)`. Pass a callback or an Asio completion token. Omitting the token uses the view executor's Asio default completion token.

Zero is the only valid input flag value. An invalid integral value completes with `invalid_argument` before an empty-range or socket-state check and before invoking a completion condition. With zero flags, an empty range succeeds with count zero. A nonempty I/O round on a closed socket reports `bad_descriptor`.

## Interpret completion

The count is in datagrams. A zero-byte datagram still counts as one. Each native round considers up to `asio::mmsg::max_batch_size` (1024) descriptors. Buffer-sequence segment limits depend on the backend, including the native `msg_iovlen` range and `IOV_MAX` on POSIX. An invalid first descriptor fails the round. An invalid later descriptor can limit the usable prefix.

A `*_some` operation that completes `k` datagrams succeeds and commits only the first `k` descriptors. A composed call can report both a nonzero accumulated count and an error from a later round. Read the metadata only for the completed prefix. A truncated receive succeeds, writes the available buffer capacity, and sets `asio::mmsg::message_truncated` in the descriptor's output `flags`. Native Asio UDP truncation reporting varies by platform.

With 32 receive slots and one incoming datagram, `recvmmsg_from_some` can complete with one. The default `recvmmsg_from` can continue waiting to fill the remaining slots. `asio::transfer_at_least(1)` completes once the threshold is reached, and the last round can deliver more than one datagram. Use `asio::transfer_exactly(1)` to cap that request at one.

## Manage lifetime, concurrency and cancellation

The view may be destroyed after creating an operation. Keep the borrowed socket alive and at a stable address while the operation exists. Avoid moving or rebinding it, or closing and reopening it while a request is still outstanding. Keep descriptor addresses stable from the moment a deferred operation is created through completion or destruction. Keep payload storage and buffer sequences valid through their use. Growing a vector can invalidate both descriptor and buffer addresses.

Serialize initiation, cancellation and close for a shared socket. Keep at most one read and one write in flight on that socket, including native Asio operations in the same direction. On Windows, batch I/O can enable native nonblocking mode internally. `socket.non_blocking()` is the separate user-facing setting for synchronous behavior.

Primitive asynchronous operations support Asio's `terminal`, `partial` and `total` per-operation cancellation. Composed operations accept terminal and partial cancellation and filter out pure total cancellation. A cancellation request can race with completion, and closing a socket preserves data already transferred. Handle the reported error and count together.

Default asynchronous completion avoids inline re-entry during initiation. An explicitly associated immediate executor can dispatch an already-ready completion during initiation. `io_context::stop()` pauses dispatch. On context destruction, abandoned operations release their handlers without calling them or committing that round's descriptor metadata. A datagram may already have been sent or consumed, and a receive buffer may already contain payload bytes.
