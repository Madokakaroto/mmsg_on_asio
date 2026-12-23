# mmsg_on_asio

A C++20 extension for batched UDP I/O on existing standalone Asio sockets.
`asio::mmsg::udp_mmsg_view` borrows a socket and uses its executor. Connected
and unconnected UDP support synchronous calls, callbacks and coroutines.
[API reference](docs/api.md)

## Platforms

- **Windows x64** uses Winsock and IOCP.
- **Linux x86_64 and AArch64** use `sendmmsg` and `recvmmsg` with epoll.
- **Android arm64-v8a, API 24** has Tier 2 cross-build support with NDK r30.

## Consume from CMake

Use CMake 3.21+, a C++20 compiler and standalone Asio 1.38.2. From a Git
checkout, initialize Asio with `git submodule update --init third_party/asio`.

```cmake
add_subdirectory(external/mmsg_on_asio)
target_link_libraries(my_app PRIVATE mmsg::mmsg)
```

Include `<mmsg/mmsg.hpp>`. The library is header-only by default. Installation,
external Asio setup and migration for separate compilation are covered in the
[build guide](docs/building.md).

## Build and test

Run from the library root. On first configuration, append
`-G "Visual Studio 17 2022" -A x64` on Windows or `-G Ninja` on Linux.

```sh
cmake --preset debug
cmake --build --preset debug
ctest --preset debug
```

Use `release` for a Release build.

## Examples and changes

- [Synchronous batches](examples/sync.cpp)
- [Asynchronous callbacks](examples/callback.cpp)
- [C++20 coroutines](examples/awaitable.cpp)
- [Changelog](CHANGELOG.md)

[License](LICENSE) · [Copyright and third-party notices](NOTICE)
