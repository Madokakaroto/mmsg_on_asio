# G05 · 用户合同、接入说明与示例

[主计划](../release-1.0.md#dispatch) · [共用测法](../release-1.0.md#commands)。面向拿到源码包、看不到内部计划的 C++ 开发者。用户文档沿用根 README 的英文；例子注释为 ASCII。无需另建网站。遇到实现与已定合同不符，退对应实现卡，不在说明书里悄悄改语义。

<a id="doc01"></a>
### [ ] DOC01 · 把行为从施工合同提炼为 API 说明

- **前置 / 证据**：API06、PORT08。现 README 只说保持存活，未说明地址稳定、默认接收是否等待、错误与部分完成如何共存。新增 `docs/api.md`，按“选接口 → 构造描述符 → 启动 → 解释结果 → 并发与取消”编排，不能要求用户回查旧计划。
- **公开面**：列明伞头、`basic_mmsg_socket_view<udp,E>` / `udp_mmsg_view`、四个描述符的字段和读写方向。`*_some` 是成员，组合算法同时可从 `asio::` 和 `asio::mmsg::` 调用；四个方向均有同步与 `async_`，给出 flags、条件、ec、token 的相对顺序及省略规则。可写、连续、定长可查询、borrowed range；举左值 vector/array、右值 span 和拒绝临时 owning container 的例子。
- **结果**：flags 仅零，先拒绝非法值，再看空批，再看关闭。单位为报文；零字节算 1 条。首轮上限 1024，分段受平台限制，不把 POSIX `IOV_MAX` 写成 Windows 上限。单轮进展 k 即成功，只提交前 k 项；组合可伴错误返回非零累计进度。说明输入 flags 与接收输出标志不同：截断成功、写入量为容量、`message_truncated` 置位；不宣称原生 Asio 一定报 `message_size`。举 32 个槽只来 1 包：`*_some` 可返回 1，默认 `transfer_all` 可继续等；`transfer_at_least(1)` 并非最多 1。
- **生命周期**：列出 view 可先销毁、socket 不得搬移/重绑/在途关后重开、从创建 deferred 即保持描述符地址直到完成、负载实际使用期有效。共享 socket 的发起/取消/关闭串行化，同向不重叠，可一发一收；Windows 可改变内部 native non-blocking，区分用户 `non_blocking()`。原语三档取消，组合过滤纯 total；已完成与取消可竞争，关闭不撤销已完成数据。`stop()` 不等于销毁，abandon 不回调、不提交本轮元数据、不保证回滚 payload。默认异步不立即重入，显式 immediate executor 有区别。
- **验证 / 预期**：对照 `preflight`、`sync_some`、`batch_op`、`finish_op` 及 J03/J04、C05、T02、G05、Q02、J07/J09 的实际断言逐项核读。禁止承诺所有调用零分配、一次 syscall、非阻塞立即返回或任意线程共享。

<a id="doc02"></a>
### [ ] DOC02 · 安装与模式选择说明

- **前置 / 证据**：CFG10、PKG07。旧用户曾只编一个 `<mmsg/impl/src.hpp>`，新入口不再代编 Asio。新增 `docs/building.md`。
- **改动**：列支持平台、最低工具、固定 Asio、版本门禁、子模块初始化、外部路径/已有目标、`add_subdirectory`、`cmake --install`、`find_package`、`mmsg::mmsg`。给出 H/S/D 选择和一个 provider TU 实例；已有 Asio 提供者只补扩展实现，不重复 Asio。解释实现头顺序、预编译头、实现侧与使用侧宏、CRT/异常/命名空间配置一致，Windows 没有单独 mmsg 导出要求。
- **无异常**：明确宿主负责 `[[noreturn]] asio::detail::throw_exception`，带正确命名空间和签名；推荐同步 ec、callback、`as_tuple` 或 `redirect_error`；保留默认抛错路径的宿主策略。区分批次临时内存不足和上游/用户 allocator 失败。列出 CMake/CTest 的普通、压力和消费者入口，不引用开发机器或私有工具。
- **验证 / 预期**：与 `tests/modes/`、`tests/installed/` 中已通过的用法逐行比对。按文档在独立消费树走安装 → 配置 → 构建 → CTest，不能靠当前源码 include。当前版本不是 1.0 时勿声称已发布；RC01 复核版本示例。

<a id="doc03"></a>
### [ ] DOC03 · 有 main 的同步示例与可选构建入口

- **前置 / 证据**：DOC01–02。原 `tests/*instantiations.cpp` 是被 `tests/consumer/main.cpp` 调用的测试 TU，不是独立用户程序。
- **改动**：根顶层加 `MMSG_BUILD_EXAMPLES` 默认 OFF；`examples/CMakeLists.txt` 和 `examples/sync.cpp`，每个例子独立可执行、只链接 `mmsg::mmsg`，不引用 tests、私有头或第三方工具。遵循项目私有警告策略。`BUILD_TESTING` 且原生时注册 `mmsg.example.sync`，标签 `examples`，超时 10 秒；关闭测试仍可单独构建。示范两个不同长度的数据报，先发后收，`error_code&` 处理、按条数遍历并检查来源、内容、字节数和截断位，失败非零。
- **验证 / 预期**：`cmake --preset debug -DMMSG_BUILD_EXAMPLES=ON`，正常构建，测 `example.sync`，预期 2 包且逐包长度和 payload 匹配。用顶层 OFF 和子工程接入对照确认没有示例目标泄漏，不改变普通使用者默认配置。

<a id="doc04"></a>
### [ ] DOC04 · 回调与 C++20 协程示例

- **前置 / 证据**：DOC03。两例共享构建规则，不能共享隐式全局 socket 或靠测试支持库管理生命周期。
- **改动**：`examples/callback.cpp` 先挂一次 `async_recvmmsg_from_some`，再 `async_sendmmsg_to_some`，在 `io.run()` 后检查收发各一次、来源与 3 字节内容。`examples/awaitable.cpp` 用具名协程和 `co_spawn` 演示组合收发、`as_tuple(use_awaitable)` 处理错误；先让数据可达或并发发起，不能在启动发送前等待接收结束。数据存储活过回调，处理结束错误，不捕获悬垂临时闭包；失败能取消对端挂起，设有界退出。
- **验证 / 预期**：新增 `mmsg.example.callback`、`mmsg.example.awaitable`；同 DOC03 标签。`ctest --preset debug -L "^examples$" -V` 与 Release（也须显式开启示例）各 3/3。检查真正的完成次数、条数、逐包内容及退出码；没有网络对端或固定端口依赖。

<a id="doc05"></a>
### [ ] DOC05 · 入口与变更日志

- **前置 / 证据**：DOC01–04。用户要求 README 只留项目总体信息；分离实现迁移必须可被旧用户发现。
- **改动**：根 `README.md` 保留用途、平台和支持等级、最短接入、最短构建测试命令，指向 API、构建说明、三个独立示例、`CHANGELOG.md`；不重新塞入验收数字、内部任务或绝对路径。新增 `CHANGELOG.md` 的 Unreleased，列 flags、实现入口迁移、版本约束、模式、已知平台限制。不把 Android 转签为运行通过，不将建议许可证写成已获授权。
- **验证 / 预期**：从 README 逐个打开相对链接，按 DOC03–04 确认可执行示例与说明相符。读者不接触 `docs/plans/` 也能选用例、解释结果并处理升级。版本与日期待 RC01 核对，禁止在通过后另改被测文档。
