# G03 · 公开头兼容、构建诊断与追踪

[主计划](../release-1.0.md#dispatch) · [共用测法](../release-1.0.md#commands)。顺序 PORT01–08；默认依赖 CFG10 的已完成实现，平台专属验证可按主计划转交。警告选项只作用于项目自己的目标，不得改 Asio、父工程或 `mmsg::mmsg` 使用要求。新增 C++ 夹具均要用正式 CMake 目标。

<a id="port01"></a>
### [ ] PORT01 · Windows 头先包含

- **前置 / 证据**：CFG10。`batch_result.hpp::commit` 的 `std::min(...)` 和 `mmsg_ops.hpp::checked_add` 的 `...::max()` 会被已有的函数式宏展开。`preflight` 的 `std::min<N>` 后接 `<`，不是第三处宏问题。
- **改动**：分别用 `(std::min)(...)`、`(std::numeric_limits<std::size_t>::max)()`；`preflight` 改用 `(std::min)(size, asio::mmsg::max_batch_size)` 并确保直接可见，不再写第二个 1024。不得要求用户定义 `NOMINMAX` 或在项目头全局 `#undef`。
- **验证 / 预期**：新增 Windows `tests/windows_include_order.cpp` → `mmsg.port.win_headers`。先 `<winsock2.h>`、`<windows.h>`，确认测试未由构建选项预先屏蔽宏，再含伞头并实例化发送与接收路径。应可编译运行；测 `D04, D06, D07, J04`，批次 1025 仍截至 1024，整数溢出仍拒绝。

<a id="port02"></a>
### [ ] PORT02 · 实际 Asio 版本的编译门禁

- **前置 / 证据**：CFG10。`socket_service_bridge.hpp` 依赖内部 `impl_`、启动函数和取消类型；只查路径中有 `version.hpp` 不够。
- **改动**：`include/mmsg/detail/config.hpp` 在桥接头之前直接包含 `<asio/version.hpp>`。`ASIO_VERSION < 103802` 拒绝并报最低要求；`== 103802` 正常；更高版本默认拒绝并给出 `ASIO_MMSG_ALLOW_UNVALIDATED_ASIO` 显式试用提示。放行仅作用于更高版本，不关闭 IOCP、CancelIoEx、epoll 等旧限制，不宣传新版本已兼容。
- **验证**：新增 `tests/compile_fail/asio_version.cpp`，先含真实版本头，**只在夹具 TU** 重设 `ASIO_VERSION` 模拟 103801、103803。用现有 `tests/cmake/run_common.cmake` 配置构建机制增加 `mmsg.port.asio_old`、`mmsg.port.asio_new` 两个 `negative` 测试，分别断言编译失败且匹配指定诊断；old 即使传放行也须拒绝。new 同源加放行后编译成功作正对照。不篡改 Asio 文件或输入路径。
- **预期**：测 `port.asio_old, port.asio_new, B02, G13.versioned` 及 `ctest --preset negative -V`。旧四个负例仍在，新增两个，区分预期 `#error` 与找不到头。模拟值仅证明门禁分支，不能充当新 Asio 兼容测试。

<a id="port03"></a>
### [ ] PORT03 · 头文件独立性、窄化和循环空桩

- **前置 / 证据**：PORT02。`detail/mmsg_ops.hpp::ensure_native` 的 `state_type` 未使用；`fill_header` 的 `msg_iovlen` 在不同 libc 宽度不同。`mmsg_socket_view.hpp` 尾部只为包含一个反向包含自己的 `.ipp`。
- **改动**：删无用局部别名；`segment_limit` 将 POSIX 实际分段上限同时限制在 `decltype(msghdr::msg_iovlen)` 可表示范围，在 `measure` 确认后 `fill_header` 显式转换。保留 `IOV_MAX` / `sysconf` 和非法首项/后项前缀规则。仅移除 `include/mmsg/impl/mmsg_socket_view.ipp` 这一空桩和对应 include，先查无其他有效引用，不动模板定义及真正的 service `.ipp`。为每个公开头补足必要的直接 include。
- **验证 / 预期**：`tests/headers/` 下为 `mmsg_types.hpp`、`mmsg_socket_view.hpp`、`sendmmsg.hpp`、`recvmmsg.hpp`、`mmsg.hpp` 分别建首包含编译 TU，组成默认构建的 OBJECT 目标 `mmsg_headers`，后续 PKG01 补版本头；`impl/src.hpp` 仍按专用模式测。构建该目标，测 `D08, D09, D10, C07, G13.versioned`，Linux 加 `P01, P04`。无 musl 工具链时只报类型防护已实现，不宣称 Alpine 实测。

<a id="port04"></a>
### [ ] PORT04 · MSVC 字符集与项目私有警告门禁

- **前置 / 证据**：PORT03。检查 `tests/` 实际非 ASCII 注释及 MSVC 首条诊断，不以报告中的文件数或警告条数作目标。测试未指定 `_WIN32_WINNT`；不能由库替宿主指定最低 Windows 版本。
- **改动**：新增 `cmake/MmsgWarnings.cmake` 的 `mmsg_project_warnings(target)`，仅顶层 `MMSG_STRICT_WARNINGS=ON` 时对本项目正常 C++ 目标 PRIVATE 启用 `/W4 /permissive- /WX`。MSVC 测试默认 `/utf-8`，在未由测试环境指定时明确 `_WIN32_WINNT=0x0601`；不重复定义已有宏。清理源码注释的非 ASCII 字符，保留 payload 字节、断言、错误类别及输出语义。负例单独按预期失败原因构建，Asio 作为系统头，不把 `/WX` 送给消费者。
- **验证 / 预期**：Windows `cmake --preset debug -DMMSG_STRICT_WARNINGS=ON`，干净构建 `--verbose`（首次另带 VS 参数），按目标逐个解决真实诊断，检查 `mmsg_headers`、G14、六模式及原测试；`ctest --preset smoke`、矩阵。无项目自身 C4819、未指定目标版本提示或警告降级；不允许全局 `/wd...`、删测试、改编译模式消警。Release 在 RC02 再验。

<a id="port05"></a>
### [ ] PORT05 · GCC / Clang 严格编译

- **前置 / 证据**：PORT03–04 的 helper。Linux 构建之前未明确要求转换告警；相同 Linux 目录改编译器会复用错误缓存。
- **改动**：`mmsg_project_warnings` 为 GCC、非 MSVC 前端 Clang 添加 PRIVATE `-Wall -Wextra -Wpedantic -Wconversion -Werror`。只修本项目实际告警，先检查合法范围再转换，避免把 `ssize_t` 负值变成包数。不更改 ABI、全局 flags、第三方头和父工程。不通过过滤目标、禁用整个告警类别或吞诊断换绿。
- **验证 / 预期**：在独立的本机/授权 Linux 源码工作区分别首次 `cmake --preset debug -G Ninja -DCMAKE_CXX_COMPILER=g++ -DMMSG_STRICT_WARNINGS=ON` 与 `clang++`（两份树）。构建全目标并测 `D07, D08, P01, P04, R05, G13.versioned, mode.split, mode.oom`。核对真实编译器、配置和选项；单工具链通过只记该格。多文件整改按生产头 → 夹具 → 报警的测试目标分批验证。

<a id="port06"></a>
### [ ] PORT06 · 单配置与多配置预设

- **前置 / 证据**：PORT04–05。`CMakePresets.json` 中 `default/debug/release` 同时设置 `CMAKE_BUILD_TYPE`、build/test `configuration`。Ninja 依赖前者，VS 只使用后者。删掉全部 build type 会使负例子工程拿到空配置。
- **改动**：保留现有命令名、目录、生成器选择、schema 3 和 `jobs=1`、`noTestsAction=error`。优先在顶层配置显式识别 `GENERATOR_IS_MULTI_CONFIG`，若传入 `CMAKE_BUILD_TYPE` 则校验它是可用配置并提示实际由 `--config` 选择，不据此锁死 VS 配置；Ninja 保持原预设。不得用 `--no-warn-unused-cli` 或仅空读变量遮蔽问题。
- **验证 / 预期**：`cmake --list-presets`、`cmake --build --list-presets`、`ctest --list-presets`。VS、Ninja 从干净构建树依次按原入口配置三个预设；`default` 与 `debug` 都是 Debug，`release` 实际运行 Release。分别 `ctest --preset default -L "^negative$" -V` 与 Debug / Release 同标签，核对 `$<CONFIG>`、缓存和目标路径。无未使用 `CMAKE_BUILD_TYPE` 提示，`BUILD_TESTING=OFF` 的父工程不被干预。

<a id="port07"></a>
### [ ] PORT07 · 按原生 op 生命周期插入追踪点

- **前置 / 证据**：CFG05、PORT03。参照 `asio/detail/{reactive_socket_recvfrom_op,win_iocp_socket_recvfrom_op}.hpp` 和 `impl/handler_tracking.ipp`。原 `finish_op` 的 abandon 只析构；**绝不能报告一次没有发生的 handler 调用**。
- **改动**：两份 `*service.ipp::async_some` 在 op 构造完成后、任何 ready/挂起/移交之前，对真实 op（不是取消代理）各执行一次 `ASIO_HANDLER_CREATION`，使用 context、impl、句柄及可辨认的四方向名称。`reactive_mmsg_op_base::do_perform` 需要操作级事件时用 `ASIO_HANDLER_REACTOR_OPERATION` 输出实际结果，不把条数称字节。`detail/completion.hpp::finish_op` 接管时一次 `ASIO_HANDLER_COMPLETION`；abandon 不 resolve、不 commit、无 BEGIN/END。其余分支对可写结果 ec 用 `ASIO_ERROR_LOCATION`，只在 `w.complete` / `iw.complete` 周围加 `ASIO_HANDLER_INVOCATION_BEGIN/END`，传 binder 实值，释放后不读 op。
- **验证 / 预期**：直接包含必要追踪头，关闭宏时不新增分配、执行顺序与 ABI 承诺。测 `A01, A04, T11, Q02, Q05, FM03, mode.rollback`，Windows 加 `J07, I06`，Linux 加 `R05, R08`。独立追踪开关由 PORT08 验证；standalone 的错误位置宏默认空操作，不要求虚构文件行号。

<a id="port08"></a>
### [ ] PORT08 · 追踪打开时的真实冒烟

- **前置 / 证据**：PORT07。普通编译下追踪宏为空，原测试绿不能证明打开后的语义。
- **改动**：新增 `tests/handler_tracking.cpp` 和独立头文件模式目标 `mmsg_tracking`，只对此目标 PRIVATE 定义 `ASIO_ENABLE_HANDLER_TRACKING`。注册 `mmsg.track.normal`、`mmsg.track.immediate`、`mmsg.track.abandon`。分别用挂收后发送、预投 + 绑定显式 immediate executor、挂收后销毁 context；外层计数/资源长于内层。用进程退出码断言成功结果、执行位置或零回调，不用日志判分器。
- **验证 / 预期**：`ctest --preset debug -R "^mmsg[.]track[.]" -V`，Release 同测。按 op 名和非零 ID 人工抽查该次 `@asio`：前两项各一次创建与实际调用起止，abandon 有未调用销毁标记 `~`，不得有该 ID 的调用开始。忽略其他 Asio 内部 ID、时间戳与顺序无关噪音。再测 `T11, FM03` 确认普通目标未混开宏。
