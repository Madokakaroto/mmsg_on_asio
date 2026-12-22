# mmsg_on_asio

A C++20 extension for batched UDP I/O on existing [standalone Asio](https://think-async.com/Asio/)
sockets. `asio::mmsg::udp_mmsg_view` borrows a socket and uses its executor.
No separate event loop is required.

Use `*_some` to send or receive part of a batch. The composed operations
`sendmmsg`, `recvmmsg`, `sendmmsg_to` and `recvmmsg_from` can make multiple
attempts. Both connected and unconnected sockets support synchronous calls
and `async_` variants with callbacks or coroutines.

Completion counts are in **datagrams**, not bytes. Each descriptor reports
its own `bytes_transferred`. Keep the socket, descriptors and payload buffers
alive until the operation completes.

## Platforms

- **Linux**: native `sendmmsg` / `recvmmsg` with epoll, tested on AArch64.
- **Windows**: Winsock with IOCP, tested on x64. A batch may use multiple system calls.
- **Android**: native `sendmmsg` / `recvmmsg` with epoll. The current version
  was cross-compiled and linked for arm64-v8a (API 24), not run on a device.

## Consume from CMake

Requires CMake 3.21+, a C++20 compiler and standalone Asio. Initialize the
pinned Asio 1.38.2 submodule with `git submodule update --init third_party/asio`
from the library root. The extension uses Asio internals, so other versions
require validation.

```cmake
add_subdirectory(external/mmsg_on_asio)
target_link_libraries(my_app PRIVATE mmsg::mmsg)
```

Include `<mmsg/mmsg.hpp>`. The library is header-only by default. For separate
compilation, define `ASIO_SEPARATE_COMPILATION` consistently and include
`<mmsg/impl/src.hpp>` in exactly one translation unit.

See the [socket operations](tests/mmsg_instantiations.cpp) and
[composed operations](tests/composed_instantiations.cpp) for examples.

## Build and test

Run from the repository root. On first configure, append `-G "Visual Studio 17 2022" -A x64`
on Windows or `-G Ninja` on Linux to the first command.

```sh
cmake --preset debug
cmake --build --preset debug
ctest --preset debug
```

Replace `debug` with `release` for a Release build.
