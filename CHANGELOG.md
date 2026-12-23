# Changelog

## 1.0.0

- Check all integral input flags before conversion. Only zero is accepted.
- Publish extension version macros and a relocatable CMake package exporting `mmsg::mmsg`.
- Align header-only, separate-compilation and shared-library builds with Asio, including `ASIO_NO_EXCEPTIONS`.
- Separate the implementation entries. Existing users of `<mmsg/impl/src.hpp>` must also compile `<asio/impl/src.hpp>` once if the application does not already provide an Asio implementation. See the [build guide](docs/building.md).
- Validate the included standalone Asio version against 1.38.2. Trying a newer version requires `ASIO_MMSG_ALLOW_UNVALIDATED_ASIO`.
- Add handler tracking and standalone synchronous, callback and coroutine examples.
- Windows uses IOCP and may use multiple system calls per batch. Linux uses epoll and native batch calls.
- Establish Tier 2 cross-build support for Android arm64-v8a at API 24 with NDK r30.
