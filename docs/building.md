# Building and consuming mmsg_on_asio

Use CMake 3.21 or newer, a C++20 compiler and standalone Asio 1.38.2. The native backends are Windows x64 with IOCP and Linux x86_64 or AArch64 with epoll. Windows requires `CancelIoEx`. Android arm64-v8a at API 24 has Tier 2 cross-build support.

The public headers check the `ASIO_VERSION` they actually include. Versions below 1.38.2 are rejected. Define `ASIO_MMSG_ALLOW_UNVALIDATED_ASIO` consistently across translation units to try a newer Asio. The platform requirements still apply. The extension's own version macros are in `<mmsg/version.hpp>`.

## Use the source tree

In a Git checkout, initialize the pinned dependency from the library root.

```sh
git submodule update --init third_party/asio
```

Then add the library and link its interface target in your CMake project.

```cmake
add_subdirectory(external/mmsg_on_asio)
target_link_libraries(my_app PRIVATE mmsg::mmsg)
```

For a source archive or a checkout without the submodule, or to integrate with a host-managed Asio setup, standalone Asio is resolved in the following order:

1. `MMSG_ASIO_INCLUDE_DIR`: an explicit include directory containing both `asio.hpp` and `asio/version.hpp`. Relative paths are resolved against the top-level `CMAKE_SOURCE_DIR`.
2. An existing `asio::asio` target in the current scope (local `ALIAS` targets are unwrapped for `$<BUILD_INTERFACE:...>`).
3. The initialized repository submodule at `third_party/asio/include` (source-tree builds only).
4. An external `asio` config package via `find_package(asio CONFIG QUIET)` supplying `asio::asio` (skipped when `CMAKE_DISABLE_FIND_PACKAGE_asio` is enabled).

If none of these apply, `mmsg::mmsg` leaves Asio unattached so the host project can link its own Asio target or supply headers via its toolchain; `<mmsg/detail/config.hpp>` still validates `ASIO_VERSION` at compile time. `mmsg::mmsg` supplies the C++20, standalone Asio, thread and platform link requirements to its consumers.

## Install and find the package

Run these commands in the mmsg_on_asio source directory and choose a local installation prefix. Packaging and installation do not require Asio when tests, examples and benchmarks are disabled. For the first configure, add `-G "Visual Studio 17 2022" -A x64` on Windows or `-G Ninja -DCMAKE_BUILD_TYPE=Release` on Linux.

```sh
cmake -S . -B build/package -DBUILD_TESTING=OFF -DMMSG_INSTALL=ON
cmake --build build/package --config Release
cmake --install build/package --config Release --prefix "<prefix>"
```

The package contains the extension headers and CMake files. Supply Asio separately. Installed consumption uses the same resolution order without the bundled submodule step: `MMSG_ASIO_INCLUDE_DIR`, an existing `asio::asio` target, or `find_package(asio CONFIG QUIET)` providing `asio::asio` (skipped when `CMAKE_DISABLE_FIND_PACKAGE_asio` is enabled). If none are present, link the host's own Asio target alongside `mmsg::mmsg`. Set `CMAKE_PREFIX_PATH` to the installed prefix and use the same interface target as the source build.

```cmake
cmake_minimum_required(VERSION 3.21)
project(my_app LANGUAGES CXX)

find_package(mmsg_on_asio 1.0 CONFIG REQUIRED)
add_executable(my_app main.cpp)
target_link_libraries(my_app PRIVATE mmsg::mmsg)
```

Include `<mmsg/mmsg.hpp>` in the application. To test a real installed package with the supplied independent consumer, run the following from the library root. Use absolute paths for `<prefix>` and `<asio-include>` when invoking from the library root (relative `MMSG_ASIO_INCLUDE_DIR` paths resolve against `tests/installed`). On Windows, add `-G "Visual Studio 17 2022" -A x64` to the first command. On Linux, add `-G Ninja -DCMAKE_BUILD_TYPE=Debug`.

```sh
cmake -S tests/installed -B build/package-client "-DCMAKE_PREFIX_PATH=<prefix>" "-DMMSG_ASIO_INCLUDE_DIR=<asio-include>" "-DEXPECTED_VERSION=1.0" -DBUILD_TESTING=ON
cmake --build build/package-client --config Debug
ctest --test-dir build/package-client -C Debug --no-tests=error
```

Top-level installs default to enabled. `MMSG_INSTALL` defaults to `OFF` when mmsg_on_asio is added as a subdirectory.

## Choose an Asio compilation mode

Apply the same Asio compilation settings to the provider and all its consumers.

| Mode | Build settings | Implementation |
| --- | --- | --- |
| Header-only | Default Asio settings | Include the public header where needed |
| Separate compilation | `ASIO_SEPARATE_COMPILATION` | Compile one Asio implementation and one extension implementation |
| Shared-library provider | `ASIO_DYN_LINK` | Compile both implementations into the host's Asio provider and link that shared library into the application |

For a provider that contains both implementations, use one translation unit with these entries in order.

```cpp
#include <asio/impl/src.hpp>
#include <mmsg/impl/src.hpp>
```

Use implementation entries before public Asio headers, including Asio headers in a precompiled header. When an application already builds the Asio implementation, add the extension implementation once to the provider. Asio implementation files use `ASIO_SOURCE`. Keep that macro on the implementation side. The extension follows Asio's `ASIO_DECL` rules and shares the provider's library and link settings. On Windows, the extension does not require any additional exported mmsg symbols. Use consistent compiler, CRT, exception and Asio namespace settings across linked objects.

### Build without exceptions

All three modes support `ASIO_NO_EXCEPTIONS`. Define it consistently in the build and make the host policy visible to translation units that instantiate Asio's exception path. For example, a host that terminates on an unexpected error can supply the following definition.

```cpp
#include <asio/detail/throw_exception.hpp>
#include <cstdlib>

namespace asio {
ASIO_INLINE_NAMESPACE_BEGIN
namespace detail {
template <class Exception>
[[noreturn]] void throw_exception(const Exception& error ASIO_SOURCE_LOCATION_PARAM) {
  (void)error;
#if defined(ASIO_HAS_BOOST_SOURCE_LOCATION)
  (void)loc;
#endif
  std::abort();
}
}
ASIO_INLINE_NAMESPACE_END
}
```

Use `error_code&` for synchronous operations and an error-aware callback, `asio::as_tuple` or `asio::redirect_error` for asynchronous operations. Errors on the default throwing path still use the host policy. If the extension cannot allocate temporary batch storage, the affected round reports `asio::error::no_memory`. Asio and user handler allocations follow their own failure behavior.

## Run the project's tests

From the library root, add `-G "Visual Studio 17 2022" -A x64` on Windows or `-G Ninja` on Linux for the first configuration of each preset.

```sh
cmake --preset debug
cmake --build --preset debug
ctest --preset debug
ctest --preset smoke
ctest --preset negative -V
ctest --preset stress --repeat until-fail:20
cmake --build --preset debug --target mmsg_check_consumers
```

Use `release` for the Release configure, build and test presets. The consumers target exercises source integration with the pinned checkout and, when installation is enabled, independent consumers of the relocated package. For a source archive without a submodule, use the installed-consumer procedure above with an external Asio include directory.

Enable the standalone examples with `cmake --preset debug -DMMSG_BUILD_EXAMPLES=ON`.
Build the preset and run `ctest --preset debug -L '^examples$'`. All three programs use local UDP loopback.

On native Linux, `asan-ubsan` and `tsan` are independent configure, build and test presets for GCC or Clang. The [receive benchmark](benchmark.md) uses a separate, non-instrumented Release configuration.

## Cross-compile for Android

The Windows x64 build baseline uses Android NDK r30 (30.0.16248370, Clang 21.0.0), CMake 3.31.10 and Ninja 1.13.2. Replace `<NDK>` with the NDK directory. If Ninja is outside your `PATH`, pass `-DCMAKE_MAKE_PROGRAM=<ninja-path>` to both configure commands. These commands build for arm64-v8a at API 24, link both consumer modes and instantiate the native test templates in a separate build tree.

Development testing also passed 35 selected cases in an AArch64 Android 14 container at API 34. The release support level covers cross-compilation and linking.

```sh
cmake -S tests/consumer -B build/android/consumer -G Ninja "-DCMAKE_TOOLCHAIN_FILE=<NDK>/build/cmake/android.toolchain.cmake" -DANDROID_ABI=arm64-v8a -DANDROID_PLATFORM=android-24 -DCMAKE_BUILD_TYPE=Release -DBUILD_TESTING=OFF
cmake --build build/android/consumer --target consumer_header_only consumer_separate
cmake -S . -B build/android/native-tests -G Ninja "-DCMAKE_TOOLCHAIN_FILE=<NDK>/build/cmake/android.toolchain.cmake" -DANDROID_ABI=arm64-v8a -DANDROID_PLATFORM=android-24 -DCMAKE_BUILD_TYPE=Debug -DBUILD_TESTING=ON -DMMSG_INSTALL=OFF
cmake --build build/android/native-tests --target mmsg_algorithms mmsg_algorithms_versioned mmsg_batch_layout mmsg_connected
```

For an archive without the Asio submodule, provide `-DMMSG_ASIO_INCLUDE_DIR=<asio-include>` to both configure commands.
