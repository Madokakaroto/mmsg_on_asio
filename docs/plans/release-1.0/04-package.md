# G04 · CMake 版本、安装导出与外部消费

[主计划](../release-1.0.md#dispatch) · [测法](../release-1.0.md#commands)。CMake ≥3.21；不用更新版本才支持的 `FILE_SET HEADERS`、`--fresh` 或 workflow。唯一用户目标仍是 `mmsg::mmsg`，仅 INTERFACE，不替用户编译实现 TU。开发阶段版本跟随当前 `project()`；只有 RC01 切换 `1.0.0`，验收前不要先发版。

<a id="pkg01"></a>
### [ ] PKG01 · 版本头及一致性门禁

- **前置 / 证据**：API06、PORT02–03。根 `CMakeLists.txt` 为 0.1.0，伞头没有版本，下游直接用 `include/` 时也应可读。
- **改动**：新增纯预处理 `include/mmsg/version.hpp`，`ASIO_MMSG_VERSION_MAJOR/MINOR/PATCH` 与 `ASIO_MMSG_VERSION = major*100000 + minor*100 + patch`（minor < 1000，patch < 100），伞头包含。保持源码树直接可用，不依赖 configure 生成头。`mmsg_headers` 加独立版本 TU；`tests/descriptor_smoke.cpp` 用本项目 CMake PRIVATE 期望值做静态一致性断言，避免父 `CMAKE_PROJECT_VERSION` 污染。
- **验证 / 预期**：编译两个目标，测 `descriptors.asio_loopback`。初始为 0.1.0 / 100，RC01 为 1.0.0 / 100000。检查版本宏不是 Asio 的 `ASIO_VERSION`，直接用安装伞头也能读取。

<a id="pkg02"></a>
### [ ] PKG02 · 构建树依赖选择与父工程隔离

- **前置 / 证据**：PKG01。现有根脚本在建目标前强查子模块路径。`verify_matrix.cmake::fx02_run` 又检查默认和显式 `MMSG_ASIO_INCLUDE_DIR:PATH`。不可删除原四组或把测试依赖带入父工程。
- **改动**：在根与 `cmake/MmsgAsio.cmake` 中定义构建时选择规则。明确提供的非空 `MMSG_ASIO_INCLUDE_DIR` 须含 `asio.hpp` 与 `asio/version.hpp`，路径无效即诊断；未显式指定时优先已存在的 `asio::asio`（或明确为 standalone 的 `asio` 目标），最后才用固定子模块。区分显式路径和上次自动缓存的默认值，避免二次配置静默换源。优先级只选择一个提供者；显式路径与外部目标同时存在时只接前者并说明。不要创建冒名的全局 Asio 目标或联网下载。
- **约束**：原顶层固定基线构建仍保留真实 PATH 缓存供负例/旧矩阵使用。目标来源无法提供可核路径时，纯 `add_subdirectory` 和安装消费必须可用；依赖固定路径的顶层验收须显式要求固定路径，不默用另一份头。链接 `Threads::Threads`、Windows 的 `ws2_32/mswsock`、`cxx_std_20` 和 `ASIO_STANDALONE` 不变。
- **验证 / 预期**：顶层重配两次再跑矩阵，默认/显式仍走指定 Asio，父保持 C++17，OFF 不注册测试。外部目标优先的独立对照在 PKG05–06；暂不宣称已覆盖。不得放松 `tests/consumer/CMakeLists.txt` 的目标隔离检查。

<a id="pkg03"></a>
### [ ] PKG03 · 生成可搬迁的导出目标

- **前置 / 证据**：PKG02。`mmsg::mmsg` 是 ALIAS；直接导出实体将产生错误名字。现有源码、Asio 路径都不能进入安装接口。
- **改动**：根加 `MMSG_INSTALL`（顶层默认 ON，子工程默认 OFF，可显式开启）。`GNUInstallDirs`；实体 `mmsg_on_asio` 设 `EXPORT_NAME mmsg`。库头路径分别用 `BUILD_INTERFACE` 与相对 `INSTALL_INTERFACE`；Asio 的源码路径/构建目标仅留在构建接口，安装消费时由 PKG04 补齐。安装 `include/mmsg/` 下完整 `.hpp/.ipp`，`install(TARGETS ... EXPORT ...)` 与 `install(EXPORT ... NAMESPACE mmsg:: ...)` 输出至 `${CMAKE_INSTALL_LIBDIR}/cmake/mmsg_on_asio`。不要把 Asio、测试、计划、绝对前缀或本机警告选项打入导出文件。
- **验证 / 预期**：顶层 Debug 重配，`cmake --install build/native/debug --config Debug --prefix build/pkg-check/targets`（新前缀）。查目标名 `mmsg::mmsg`、版本头、实现入口和后端 `.ipp` 均在；导出文件没有指向源码树的绝对 include。矩阵中父工程默认不出现本库安装规则或额外构建目标。

<a id="pkg04"></a>
### [ ] PKG04 · Config 与依赖恢复

- **前置 / 证据**：PKG03。导出目标引用 Threads 且依赖 standalone Asio；只有 Targets 文件仍不足以 `find_package`。
- **改动**：使用 `CMakePackageConfigHelpers`、`cmake/mmsg_on_asioConfig.cmake.in` 的 `@PACKAGE_INIT@` 与 `write_basic_package_version_file(... COMPATIBILITY SameMajorVersion ARCH_INDEPENDENT)`。包模板中 `include(CMakeFindDependencyMacro)`，先 `find_dependency(Threads)`；显式本地 include 或已有 Asio 目标沿用 PKG02 规则，否则 `find_dependency(asio CONFIG)` 并检查实际导入目标名。原生 Asio checkout 未必提供包配置，保留显式 include 入口。安装端不能回退仓库子模块。可复用的 CMake helper 必须随包安装，内部相对定位。
- **细节**：载入 Targets 后只给该导入目标补上选中的依赖（路径也须成为实际 include）；重复 `find_package` 不重复加依赖、不覆盖同名异源目标。找不到依赖时返回有定位意义的 package 错误，不改变父工程全局标准/flags。固定版检查最终由 PORT02 的真实头完成。
- **验证 / 预期**：再次安装至新前缀，核对 `mmsg_on_asioConfig.cmake`、`mmsg_on_asioConfigVersion.cmake`、Targets 及必要 helper 同时存在，无构建树回指。下一卡用真正的 CXX 项目验证，不用 `cmake -P` 模拟 `add_library`。

<a id="pkg05"></a>
### [ ] PKG05 · 独立消费源码，不偷用仓库路径

- **前置 / 证据**：PKG04。旧 `tests/consumer` 固定 `add_subdirectory(../..)`，不能证明安装后可用。
- **改动**：新增 `tests/installed/{CMakeLists.txt,main.cpp,provider.cpp}`。独立 `project`、父标准 C++17、`include(CTest)`，用户源码只含公开头。默认用 `find_package(mmsg_on_asio ${EXPECTED_VERSION} CONFIG REQUIRED)`，重复查找一次，检查目标存在。`installed_header` 与 `installed_separate` 只链接 `mmsg::mmsg`；后者本地唯一 provider 含 Asio 和 mmsg 两个入口并保持 S 宏。断言消费目标获得 C++20、版本和 `ASIO_STANDALONE`；父标准保持。两条 CTest `installed.header` / `installed.separate` 各自回环，验证来源、2 包不同长度、内容和条数，正常失败非零。
- **对照**：`PROVIDER_TARGET=ON` 模拟宿主预定义 imported `asio::asio`，头由夹具参数 `TEST_ASIO_INCLUDE` 指定，该组不传 `MMSG_ASIO_INCLUDE_DIR`。只有设置 `SOURCE_UNDER_TEST` 时才用 `add_subdirectory` 替换 `find_package`；此开关可以和 `PROVIDER_TARGET` 同用。默认安装测试禁止出现 `../..`、项目源码绝对路径、库构建目录或旧 `tests/` include。
- **验证 / 预期**：在新树按下例运行，替换占位符为实际绝对路径，Windows 首次另选 VS x64 并省略 `-DCMAKE_BUILD_TYPE=Debug`，Linux 选 Ninja。`<v>` 为当次版本，最终再测 `1.0`。`2/2` 且无 `mmsg.*` 泄漏。

```sh
cmake -S tests/installed -B build/pkg-check/client "-DCMAKE_PREFIX_PATH=<prefix>" "-DMMSG_ASIO_INCLUDE_DIR=<asio-include>" -DEXPECTED_VERSION=<v> -DBUILD_TESTING=ON -DCMAKE_BUILD_TYPE=Debug
cmake --build build/pkg-check/client --config Debug
ctest --test-dir build/pkg-check/client -C Debug --no-tests=error -V
```

<a id="pkg06"></a>
### [ ] PKG06 · 移动安装前缀和反例

- **前置 / 证据**：PKG05。原 `tests/cmake/run_consumer_matrix.cmake` 检查固定路径，只有固定版环境下的两种传参，无法证明搬迁。
- **改动**：新增正式夹具 `tests/cmake/check_installed.cmake`，由 `mmsg_check_installed` 目标传父构建目录、配置、生成器/平台/工具集、编译器、版本和固定依赖。仅在新建的本组 `build/` 子目录中，CMake 安装至 A，`file(RENAME)` 移到带空格的新 B，原 A 必须消失；使用 `tests/installed` 的独立工程。依赖目录独立于安装包，可由夹具在本次 build 下用 CMake 复制固定版 Asio **头**。限制本包查找为 B，禁用 package registry 和旧缓存串用；核对实际 `*_DIR` 以及导入 include 指向 B。每个配置使用独立目录，不删除旧运行。
- **验证 / 预期**：分别验证 B + 外部 include、B + 已有目标、B + 仅外部 `asioConfig.cmake` 提供 imported target 三组，每组 `2/2`。第三组用 `tests/installed/asioConfig.cmake.in` 配置固定版头的测试包，不能假设机器装有 Asio 包。另用不含 `third_party` 的本库源码子集（根构建文件、`cmake/`、`include/`）设 `SOURCE_UNDER_TEST` + `PROVIDER_TARGET=ON` 验证父工程提供目标。负例：不兼容的大版本、显式错误 include、禁用 Asio 包发现且无其他来源，三者必须各自在预期查找/配置阶段失败并指明原因，不能因生成器/编译器缺失通过。各 `execute_process` 独立校验 rc，正例只依赖 CTest 有效退出，不解析 C++ 日志。

<a id="pkg07"></a>
### [ ] PKG07 · 接入统一测试入口

- **前置 / 证据**：PKG06。`verify_matrix.cmake::fx02_run` 当前不完整传递宿主编译器，Clang 父项目可能不小心只测了 GCC 子项目。
- **改动**：保留旧 `mmsg_check_consumers` 四组、File API 检查、`fx02_self_check` 与固定版 guard。原生顶层开启安装时让该目标同时依赖 `mmsg_check_installed`；显式关闭安装时展示仅源码测试，不可宣称安装通过。必要时经 `tests/CMakeLists.txt`、`run_consumer_matrix.cmake`、`verify_matrix.cmake` 传递真实编译器、generator platform/toolset/instance 和配置。子项目不生成矩阵目标；Android 不执行宿主测试。
- **验证 / 预期**：Debug / Release 各跑 `cmake --build --preset debug --target mmsg_check_consumers`（替换预设名）。旧自检至少保留原 16 项、ON 两组各 3/3，OFF 两组只构建，安装组独立报告，编译器和 artifact 对应真实配置。临时用本组独立构建树验证 `BUILD_TESTING=OFF` 仍可安装、`MMSG_INSTALL=OFF` 不泄漏规则。RC09 再从实际发布包验证，不以矩阵代替。
