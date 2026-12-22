# UDP mmsg · Flash 首次实现审查（2026-12-17）

**结论：BLOCK，暂不关闭 M1～M4。** 保留现有架构，按[修复计划](../plans/flash-fix/README.md)逐卡整改。本文是修复前的快照，不是进度表。问题编号固定；行号指当时的工作树，后续以文件和函数名定位。

## 范围、基线和证据强度

对照[主计划 v0.6 §5–7](../plans/udp-mmsg-extension-plan.md)及[执行分册](../plans/execution/README.md)，检查 `include/mmsg/`、`tests/`、CMake 和本机产物。当时根仓库 `main` 尚无提交，不能用两个提交的 diff 还原 Flash 的每一步；子模块是 standalone Asio 1.38.2，`8806a6803cde7054c3049d3666d3ec36786568c5`。下文 `detail/` 指 `include/mmsg/detail/`，`A/` 指 `third_party/asio/include/asio/`。

- **已编译复现**：独立 C++20 调用，使用当前公共头和固定子模块；只做语法/模板实例化检查。失败与对照见 P1-01、P1-02、P2-02。
- **静态确认**：源代码和合同或固定版 Asio 不一致。未观察到运行事故时，不将推演写成实测。
- **验收缺口**：旧测试即使返回 0，也没有排除指定错误。除非另有生产问题编号，先补测试，不据此推断实现一定错误。下文“可漏过”是静态推演，并非已经执行过变异测试。
- **平台证据**：区分旧日志、重跑旧二进制、当前源码编译、全新构建和真机运行。此次未重新完整构建 Windows/Linux，也未逐卡重演原计划 117 张卡的 RED 历史。

可保留的部分：非拥有 view 经 `socket_probe` 借用原 `io_object_impl`，Service 复用原生 reactor/IOCP；epoll 调真实 mmsg，Windows 零进度阻塞才提交 Slot-0；`batch_result` 暂存元数据，`batch_op` 共用游标和 token 链。C07 确有 32×3 段逐包内容校验，不能把 C09 的计数问题扩大为 SBO 未实现。主要风险集中在接口边界、异步销毁及测试是否真的触发目标场景。

## 一、生产代码

<a id="p1-01"></a>
### P1-01 · 四个组合异步入口的默认 token 二义性（已编译复现）

`include/mmsg/{sendmmsg,recvmmsg}.hpp:99–153,233–287`：无 flags 的短式排除了 `condition_arg<Token>`，带 flags 的短式没有。`transfer_exactly_t` 既满足条件约束也能作 `(ec,n)` 的 token。`asio::async_recvmmsg_from(v, rx, 0, asio::transfer_exactly(1))` 同时命中第 118 和 146 行的模板；connected 版本命中第 252 和 280 行。Windows GCC、NDK Clang 的四个方向均报 ambiguous。去掉 flags 或显式追加 `asio::deferred` 的发送对照通过。

`tests/algorithms.cpp:609–658 run_g13` 只测少量调用，`if (调用, false)` 永不进入失败分支，缺少约定的重载和负例矩阵。违反 [G13](../plans/execution/07-algorithms.md) 的“短式优先条件”。修复：[FI01](../plans/flash-fix/02-api.md#fi01)。

<a id="p1-02"></a>
### P1-02 · 接受的 BufferSequence 在模板内部又被拒绝（已编译复现）

`detail/message_traits.hpp:24–57` 采用 Asio traits；`A/detail/is_buffer_sequence.hpp` 允许元素转换成 Asio buffer。但 `detail/mmsg_ops.hpp:60–64,140–155` 的 `measure`、`fill_buffers` 直接要求 `(*it).size()/data()`。只提供隐式转换的 `std::array<proxy,2>` 通过 trait 后，Windows GCC 的 send_to、NDK Clang 的 recv_from 都在函数体报缺少成员。两个遍历阶段必须使用相同的转换语义，不能收窄接口或去掉接收的可写约束。原 D08/D10，修复：[FI02](../plans/flash-fix/02-api.md#fi02)。

<a id="p1-03"></a>
### P1-03 · 首轮被提前标为 continuation（静态确认）

`detail/composed.hpp:227–234,275–280`：`advance()` 在 `call_async_some` 之前置 `first_=false`，子回调入口又置一次。两个后端 `impl/*_mmsg_service.ipp` 的 `async_some` 在移动 handler 前询问 continuation；开启默认 handler hooks 时，首轮已走固定 true 分支，跳过用户 hook。影响调度提示，不等于已发生丢包。G08 没有启动该链。修复：[FL02](../plans/flash-fix/03-lifetime.md#fl02)。

<a id="p2-01"></a>
### P2-01 · abandon 过早释放关联 work（顺序确认，后果待实测）

`detail/completion.hpp:49–79 finish_op` 仅在 normal/immediate 搬出 `work_`；abandon 中 `p.reset()` 先销毁 op 内的 work，随后才析构局部 handler。对照 `A/detail/reactive_socket_recvfrom_op.hpp:129–149` 和 [A02](../plans/execution/03-async.md)：work 应活过局部 handler。若绑定另一 context 且该 work 是最后一个，handler 析构时投递的清理可能需要额外 `restart()`。现有 `tests/op_lifetime.cpp:190–213` 只检查计数，未区分这两个顺序。修复：[FL01](../plans/flash-fix/03-lifetime.md#fl01)。

<a id="p2-02"></a>
### P2-02 · 启用 Asio 版本命名空间时伞头失效（已编译复现）

`include/mmsg/mmsg_types.hpp:11` 在外层声明 `asio::mmsg`，`sendmmsg.hpp:289–299` 和 `recvmmsg.hpp` 尾部在 inline namespace 结束前又开 `namespace mmsg`。Windows GCC 加 `ASIO_ENABLE_VERSION_NAMESPACE` 后，仅从 `<mmsg/mmsg.hpp>` 接入就会在 `recvmmsg.hpp:19` 解析到两个 `mmsg`。默认宏配置没有暴露此问题。应保留唯一公共类型空间，检查算法导出及 `associator` 的位置。修复：[FI03](../plans/flash-fix/02-api.md#fi03)。

<a id="p2-03w"></a>
### P2-03W · Windows 快路径漏映射网络名删除错误（静态确认）

`detail/mmsg_ops.hpp:193–198 win_error` 直接透传 `ERROR_NETNAME_DELETED`；`A/detail/impl/socket_ops.ipp:1099–1102` 的非重叠路径映射为 `connection_reset`。同一原生错误可能因完成路径不同而对用户表现不同。**不要**覆盖 IOCP 挂起路径根据 weak token 判断 `operation_aborted` 的规则。原 W01，修复：[FI04](../plans/flash-fix/02-api.md#fi04)。

<a id="p2-03l"></a>
### P2-03L · 非空 POSIX 请求零进度被报告成功（静态确认）

`detail/impl/mmsg_ops.ipp:22–23 posix_batch` 把 `ret>=0` 全部视为成功。[P02 合同](../plans/execution/02-batch.md)要求非空请求遇异常 `ret==0` 返回 `would_block,0`，否则原语可能成功空转或让组合操作提前结束。没有声称真实内核已触发它；单条零字节 UDP 的系统返回条数是 1，不在此列。修复：[FI05](../plans/flash-fix/02-api.md#fi05)。

## 二、测试自身及验收缺口

以下编号 `VFY` 是审查编号，不是原始用例名。涉及 [C/T](../plans/execution/06-connected.md)、[G/Q](../plans/execution/07-algorithms.md) 和 [J/X](../plans/execution/08-acceptance.md)。

<a id="vfy01"></a>
### VFY01 · 协程测试引用已销毁的临时闭包（测试代码缺陷）

`tests/tokens.cpp:199–211`、`tests/composed_instantiations.cpp:153–166`、`tests/composed_loopback.cpp:461–468,483–495,501–508,531–542,564–580`：把捕获式协程 lambda **立即调用**得到的 awaitable 传给 `co_spawn`，分号后闭包销毁，之后 `io.run()` 才恢复协程并经闭包读取捕获，存在未定义行为。不是对所有 lambda 一概判错：同步 `run_case(io, lambda())` 若在该完整表达式内跑完，闭包生命周期不同。修复：[FH01](../plans/flash-fix/01-harness.md#fh01)、[FH02](../plans/flash-fix/01-harness.md#fh02)、[FH03](../plans/flash-fix/01-harness.md#fh03)。

<a id="vfy02"></a>
### VFY02 · Q05 吞异常，且“一轮限 1”未落实

`tests/composed_loopback.cpp:416–610 run_q05`：多处完成函数忽略 `exception_ptr`，取消分支以 `ok=true` 开始，异常跳过检查仍可能通过。预投两个包配 `transfer_exactly(2)` 允许一次完成，不能证明跨轮传播；strand 分支只有一包并丢弃 ec/n。修复：[FH03](../plans/flash-fix/01-harness.md#fh03)、[FH04](../plans/flash-fix/01-harness.md#fh04)。

<a id="vfy03"></a>
### VFY03 · T04 实际重复 T05，漏过 socket 适配路径

`tests/tokens.cpp:226–255` 将 socket 移给普通 socket，再对 view 调 `as_default_on`；没有验证适配后的 socket 经 CTAD 保留 executor。本次正确调用顺序的独立编译对照成功，不代表已运行无 token 协程。修复：[FH05](../plans/flash-fix/01-harness.md#fh05)。

<a id="vfy04"></a>
### VFY04 · G08 检查的是类型和连接状态，不是实际转发

`tests/algorithms.cpp:374–418` 仅比较两个 `get` 的返回类型及 `slot.is_connected()`；同类型的错误 strand、原始用户 slot、丢 allocator、从未调用 continuation hook 都可漏过。没有真实多轮发起。修复：[FL02](../plans/flash-fix/03-lifetime.md#fl02)、[FL03](../plans/flash-fix/03-lifetime.md#fl03)。

<a id="vfy05"></a>
### VFY05 · T11 没有测试 allocator、取消及销毁

`tests/tokens.cpp:592–629` 只绑定 strand 和 move-only handler，忽略 ec/n。未绑定 `bind_allocator`，没检查 op 释放早于回调，也没有 cancel/abandon 两个分支。修复：[FL04](../plans/flash-fix/03-lifetime.md#fl04)。

<a id="vfy06"></a>
### VFY06 · immediate 的目标执行位置未充分区分

补核发现 `tests/tokens.cpp:545–590 T10` 只用空批，回调无条件写 `ran_in_other=true`；缺少非法 flags、预排队和真正挂起后的对照。`tests/iocp_ops.cpp:357–415 I05` 注释有自定义 immediate，实际只跑默认和销毁。A04 的替身 op 不能证明真实 Service 分支。修复：[FL05](../plans/flash-fix/03-lifetime.md#fl05)、[FL06](../plans/flash-fix/03-lifetime.md#fl06)。

<a id="vfy07"></a>
### VFY07 · J06/J07 的哨兵先于 context 消失

`tests/udp_loopback.cpp:490–528,559–601`：J06 只在外层核对回调和捕获资源；J07 负例设置 bytes/flags/source 后直接离开作用域。结果、存储或状态比 context 先销毁，既无法安全观察销毁后的写回，也缺少相关断言。要求保护描述符元数据，不承诺内核没有写 payload。修复：[FJ01](../plans/flash-fix/04-io.md#fj01)、[FJ02](../plans/flash-fix/04-io.md#fj02)。

<a id="vfy08"></a>
### VFY08 · Windows 未验证内核成功、尚未派发时的销毁及重开

`tests/udp_loopback.cpp:58–83,604–605,646–685`：`observed_slot` 未实际接入，且按值复制的 slot 将地址写到自己的成员，外层看不到。J07 注释指向 J09，但 J09 只顺序收 `'1'`、`'2'`；没有 `WSAGetOverlappedResult` 或 close/open/bind。无法排除旧操作触碰新 socket。修复：[FJ03](../plans/flash-fix/04-io.md#fj03)、[FJ04](../plans/flash-fix/04-io.md#fj04)、[FJ05](../plans/flash-fix/04-io.md#fj05)。

<a id="vfy09"></a>
### VFY09 · J08 没有尾槽，无法发现错误的阻塞续读

`tests/udp_loopback.cpp:610–640` 仅有 1 个槽；即使实现每次尝试读满所有槽也可能通过。没有验证 Windows 清除底层非阻塞状态的前置条件。修复：[FJ06](../plans/flash-fix/04-io.md#fj06)。

<a id="vfy10"></a>
### VFY10 · Q01/Q02 未发纯 total，Q02 取消时点错误

`tests/composed_loopback.cpp:75–103,137–168` 两个 pure total 场景只用普通 handler，没绑定 signal 或 emit。`:171–209` 在 `io.run()` 前发 partial/terminal，首轮完成还没有派发，不能证明第二轮挂起时被取消。原语 J05 反而应该响应 total，不能替代组合层的过滤验证。生产 `detail/composed.hpp:173–174` 确实传了 `enable_partial_cancellation()`。修复：[FQ01](../plans/flash-fix/05-cancellation.md#fq01)、[FQ02](../plans/flash-fix/05-cancellation.md#fq02)。

<a id="vfy11"></a>
### VFY11 · Q03 新包在旧操作退出后才发送

`tests/composed_loopback.cpp:265–289` 有 Windows 轮间重开，但先 `io2.run()` 返回，后发 `'z'`。没有让新包在错误续轮的窗口内可读。此处测组合层 weak token，与 J09 原语的内核完成窗口不同。修复：[FQ03](../plans/flash-fix/05-cancellation.md#fq03)。

<a id="vfy12"></a>
### VFY12 · Q04 反向测试不检查被取消的写操作

`tests/composed_loopback.cpp:310–402` 每个方向只给一侧绑定 signal；正向只核对长度，反向发 partial 后只检查读成功，忽略 `write_st` 和第二包是否错误发出。可漏过取消完全无效。修复：[FQ04](../plans/flash-fix/05-cancellation.md#fq04)。

<a id="vfy13"></a>
### VFY13 · Q07 未证明资源释放，缺少完整尾项断言

`tests/composed_loopback.cpp:730–775` 保存了第一项和部分尾哨兵，但没有分配计数、尾 flags、首项来源检查；主线程无期限等 `first_done`，条件永不进入时只能靠进程超时。修复：[FQ05](../plans/flash-fix/05-cancellation.md#fq05)。

<a id="vfy14"></a>
### VFY14 · C09 记录后丢弃全局分配数

`tests/allocation_probe.cpp:38–63,86–95,136–198`：未覆盖对齐分配；所谓预分配 allocator 直接 `malloc`；预热走同步路径；`(void)global_allocs` 丢弃核心结果；33 槽校准在计数关闭后仅检查 `uses_heap()`。当前最多证明绑定 allocator 有使用且次数配平，**不是**发现了额外分配，也**不是**证明零额外分配。修复：[FM01](../plans/flash-fix/06-measurement.md#fm01)、[FM02](../plans/flash-fix/06-measurement.md#fm02)、[FM03](../plans/flash-fix/06-measurement.md#fm03)。

<a id="vfy15"></a>
### VFY15 · Q06 真实传了 1500 包，但未证明内容、顺序和步长

`tests/composed_loopback.cpp:620–720`：接收在发起前已发送首窗口，后续在条件内同步发，最终只查每槽长度；发送侧排空线程忽略 `got` 和 payload，只查总数与 `observed.size()>=2`。等长重复包、错序、部分调度错误可漏过。真实 UDP 不强求恰好 1024+476，精确切片由 G02 验证。修复：[FM04](../plans/flash-fix/06-measurement.md#fm04)、[FM06](../plans/flash-fix/06-measurement.md#fm06)。

<a id="vfy16"></a>
### VFY16 · Q06/Q08 的排空线程可能被过早停止

`tests/composed_loopback.cpp:693–720,873–899`：发送方 `io.run()` 返回后立刻置 `stop=true`，此时接收线程未必读完内核队列。存在误报丢包的时序窗口；本次各 20 次重跑未复现，不写成已知随机失败。修复：[FM05](../plans/flash-fix/06-measurement.md#fm05)。

<a id="vfy17"></a>
### VFY17 · Q08 的深度为零也能通过

`tests/composed_loopback.cpp:781–839,857–902`：从 `io.run()` 外发起，只有 `max_depth>8` 才失败，未证明 executor 被使用，更未证明实际发生内联。测试 executor 报告 `blocking.never` 却转发给可能内联的 base。应先证明允许且发生内联，再验证续轮不递归。修复：[FM07](../plans/flash-fix/06-measurement.md#fm07)。

<a id="vfy18"></a>
### VFY18 · T01/T02 缺少启动之前的可观察对照

补核 `tests/tokens.cpp:63–154`：T01 把投包 post 到以后，立即启动 op；T02 在未投包的空队列上读到 would_block。两者都不能区分“未启动”和“已经消费了原本应当存在的包”。多个 handler 也忽略了 ec/n。修复：[FH06](../plans/flash-fix/01-harness.md#fh06)。

## 三、交付与记录

<a id="bld01"></a>
### BLD01 · 编译/链接负例没有可重复的仓库入口

`tests/CMakeLists.txt:148–153,226–297` 注册 G14 正例和 B02 后端门禁；`include/mmsg/impl/src.hpp:10–12` 确有 header-only 拒绝，本次手工编译也按预期失败。`build/consumer-fail/` 有移除 src.cpp 的本地工程痕迹，但不是可从源码树重建、判定失败原因的测试。不是断言 Flash 从未手工验证。修复：[FX01](../plans/flash-fix/07-delivery.md#fx01)。

<a id="bld02"></a>
### BLD02 · 消费者 3/3 不代表三种构建模式

`tests/consumer/CMakeLists.txt:13–47` 的 `consumer` 和 `consumer_header_only` 源码、链接和宏相同；第三个才是 separate。父工程有隔离检查，但默认/显式同版 Asio × 测试开关的完整证据未汇集。保留兼容目标，按模式报告，不用重复数充当覆盖。修复：[FX02](../plans/flash-fix/07-delivery.md#fx02)。

<a id="bld03"></a>
### BLD03 · 平台结果不能代替同一候选的修复后复验

- Windows x64：`build/{default,x05}/Testing/Temporary/LastTest.log` 均为 98/98，`build/consumer2/Testing/Temporary/LastTest.log` 为 3/3。直接重跑已有的 97 个运行时用例和 3 个消费者均返回 0；未重跑会另建工程的 B02 编译负例。修复后执行 [FX03](../plans/flash-fix/07-delivery.md#fx03)。
- Linux AArch64：根 README 记录 GCC 12.3.1、openEuler 24.03、97/97 与 3/3；本机未取得相应原始日志，标记**未独立复核**，不推断报告真假。执行 [FX04](../plans/flash-fix/07-delivery.md#fx04)。
- Android：`build/android-consumer/{CMakeCache.txt,.ninja_log}` 支持 NDK 28.2.13676358、API 24、arm64-v8a 编译链接；两个模式的 ELF 均为 AArch64 并引用 `sendmmsg@LIBC`、`recvmmsg@LIBC`。当前两个实例化 TU 经 NDK Clang 语法检查通过。无设备运行证据，运行 `NOT-RUN`。执行 [FX05](../plans/flash-fix/07-delivery.md#fx05)。

<a id="doc01"></a>
### DOC01 · 实现状态、复核状态和任务记录没有对齐

根 `README.md:6–12,37–43` 写 M1–M3 implemented、M4 进行中；主计划开头及 §7、原执行入口仍为 M0 时点，分册 117 个原任务复选框尚未勾选。原规则要求授权才能记录，不据此判定越权或未实施。缺的是可关联候选、平台、测试和独立复审的记录，不能根据测试 ID 批量补勾。模板实际直接定义在公共头、`impl/mmsg_socket_view.ipp` 仅回含头文件，也应记录与原分册目录设计的差异，不以搬文件替代功能修复。处理：[FB01](../plans/flash-fix/README.md#fb01)、[FX06](../plans/flash-fix/07-delivery.md#fx06)、[FX07](../plans/flash-fix/07-delivery.md#fx07)。

## 如何解除 BLOCK

以修复卡里的实际观察为准。编译失败要能指向目标原因，行为测试要证明前置条件、结果和能排除的错误；平台证据须绑定同一源码候选。修复者不自签独立复审。全部必要证据齐全且复核者确认后，另记新结论，保留本文作为历史基线。
