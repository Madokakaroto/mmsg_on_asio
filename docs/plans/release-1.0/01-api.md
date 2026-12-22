# G01 · 冻结用户可见行为，先修 flags

[派发顺序](../release-1.0.md#dispatch) · [命令、失败与交接规则](../release-1.0.md#commands)。本组只改参数入口和相应测试，不碰 service、取消、组合推进或链接模式。`send_to / recv_from / send / recv` 分别指 `sendmmsg_to / recvmmsg_from / sendmmsg / recvmmsg`。`H` 表示 `std::uint64_t{1} << 32`，另测 `-std::int64_t{4294967296}`，两者在当前 32 位 `message_flags` 中都会丢掉非零高位。

<a id="api01"></a>
### [ ] API01 · 核对可执行基线（只读源码）

- **前置 / 证据**：新派发。旧计划曾以未提交树验收，当前有 Git 基线；旧日志不是本轮回归。读 [原合同 §2、§4](../udp-mmsg-extension-plan.md)、`CMakePresets.json`、`tests/CMakeLists.txt`。
- **动作**：`git status --short --branch`、`git log -1 --oneline`、`git submodule status -- third_party/asio`、`git -C third_party/asio status --short`。保留已有评审稿和用户变更；基线前移先看相对 `12d044b` 的受影响文件，不把文档提交当产品漂移。
- **验证 / 预期**：按主计划配置并构建本机 Debug，`ctest --preset debug -N` 后 `ctest --preset smoke`。原生首版名单 Windows 106 / Linux 105，smoke 应含描述符、J01、Q05、G14 共 4 项。差异须能由已落地的用例解释；子模块不符或原有 smoke 失败先交接。无需重跑历史轮次。

<a id="api02"></a>
### [ ] API02 · 建立只接受零的共享转换

- **前置 / 证据**：API01。`detail/composed.hpp::flag_arg` 接受整数；`asio/socket_base.hpp::message_flags` 是 `int`。现有 `preflight` 只能看到转换后的值。高位非零数不能穿过接口变成一次真实收发。
- **改动**：在 `include/mmsg/detail/message_traits.hpp` 放置共享 `flag_arg<T>`（从 `detail/composed.hpp` 移出原定义，补直接依赖）与 `constexpr asio::socket_base::message_flags normalize_flags(T f) noexcept`。只在原类型判断 `f == 0`，返回 `0` 或固定非零拒绝标记 `1`，该值只进现有校验，不传给内核。v1 不支持任何非零位；不靠窄化、符号位或 `sizeof` 断定。保持整数约束，不把 completion condition、token 或 `error_code` 当作 flags。
- **验证 / 预期**：`tests/batch_layout.cpp` 的 D04 增加静态与运行时断言：`0, 0ULL, false` 通过，`1, -1, true, H, -2^32, UINT64_MAX` 拒绝；拒绝值即使遇空批和关闭也优先得到 `(invalid_argument,0)`，合法空批成功。测 `D04, G05, G13, G13.versioned`。本卡仅测共享入口，不宣称公开重载已修复。

<a id="api03"></a>
### [ ] API03 · 同步 view 的四方向及抛错重载

- **前置 / 证据**：API02。`mmsg_socket_view.hpp` 四对带 flags 的同步签名在进入 `sync_impl` 前已经隐式转换；仅修内部 helper 无效。
- **改动**：每个方向保留原 `message_flags` 接口及无 flags 接口，为非 `message_flags` 的整数提供更优匹配的受约束转发重载（带 `error_code&` 和不带各一），先 `normalize_flags` 再调用原重载，排除本类型避免递归。沿用对应 `message_range<K,P,R>` 和完美转发。不要改抛错出口 `asio::detail::throw_error`。不得把浮点、自定义转换类型承诺为新增 flags 类型。
- **测试**：新增 `tests/flags_contract.cpp`、目标 `mmsg_flags_contract` 和 `mmsg.flags.view_sync`。共用 `fixture` 建真实回环两端，可选互连。`check_untouched` 对比字节数、接收 flags、来源和数据哨兵。发送失败后对端非阻塞读应 `would_block`；接收预投 `tag`，拒绝后原生读仍得 `tag`，再读空。每例独立，不让错误实现挂死。
- **验证 / 预期**：四方向分别试 `H`、负高位及 `0ULL`，错误码版应 `(invalid_argument,0)` 且无副作用，抛错版 `system_error.code()` 相同，合法对照实收发一条。测 `flags.view_sync, V05, V06, C01, C02, J04`。

<a id="api04"></a>
### [ ] API04 · 异步 view，保留 token 和延迟发起

- **前置 / 证据**：API03。`async_*_some(R&&, message_flags, Token&&)` 也先窄化。若从新重载直接调用用户回调，会破坏 `deferred` 和 immediate executor。
- **改动**：在同一 view 为四个方向分别增加受约束的非 `message_flags` 整数转发入口；保留默认 Token、`completion_token_for`、`decltype(auto)` 与现有不带 flags 重载排除整数的约束。归一后转原入口，仍由 `async_impl → async_initiate → service` 处理。不要在外层校验时访问 socket 或复制 handler。
- **测试 / 预期**：沿用 API03 的独立 fixture，加 `mmsg.flags.view_async`。四方向 `H` 默认回调发起栈次数 0、`io.run()` 后恰 1 次 `(invalid_argument,0)`，原生队列及哨兵与 API03 一致。另取 `-2^32` 显式 deferred，启动前不触发，启动后仍拒绝；`0ULL`、无 flags、默认 token 与 move-only handler 可用。测 `flags.view_async, U02, U03, T01, T02, T06, J04`。

<a id="api05"></a>
### [ ] API05 · 组合算法的全部整数入口

- **前置 / 证据**：API04。`include/mmsg/{sendmmsg,recvmmsg}.hpp` 的四个族各有 6 个带 flags 的转发点：同步抛错/错误码各有无条件两种，异步有无条件各一种。`static_cast<...message_flags>(f)` 在 `run_batch` / `batch_op::start` 前丢高位。
- **改动**：逐族把上述转换换成 `mmsg_detail::normalize_flags(f)`；不改无 flags 入口、重载消歧、`transfer_all`、token 或命名空间导出。各文件核对此类直接窄化均已消失。
- **测试**：`tests/flags_contract.cpp` 加 `mmsg.flags.composed`。四族都实例化上述 6 种签名，传 `H`；可计数条件必须调用 0 次，错误、次数、队列与哨兵按 API03–04。加空批 + 关闭 + 高位、负高位、`0ULL` 成功、`transfer_exactly(1)` 停在前缀、`as_tuple(use_awaitable)` 错误码对照。不要用超时表示成功。
- **验证 / 预期**：测 `flags.view_sync, flags.view_async, flags.composed, G04, G05, G10, G11, G12, G13, G13.versioned, Q02`。普通与版本化命名空间均可用；非法输入既不触发条件也不消费数据。新增三项均设 10 秒超时，按默认 Debug 和 Release 各跑三项。

<a id="api06"></a>
### [ ] API06 · 公开面冻结核对（不扩展接口）

- **前置 / 证据**：API05。对照 `mmsg_types.hpp`、`mmsg_socket_view.hpp::initiate_some`、`detail/composed.hpp::{run_batch,batch_op,view_access}`、`detail/completion.hpp::finish_op` 和原主计划 §2、§4。两后端 service 已有 `is_open`，不等于 view 必须暴露它。
- **判定**：1.0 的默认取舍是状态查询交给原 socket，`is_open()` 暂不新增，`native_handle()` 不新增；若用户要改变此取舍，先单列卡和有效期测试。保留两套算法限定名、ADL、版本命名空间、默认和显式 executor。地址从创建惰性操作时稳定，临时 view 可销毁；不允许底层 socket move、跨上下文重绑或在途 close 后立即重开。
- **验证 / 预期**：测 `D02, D03, V03, V04, T02, T05, G13, G13.versioned, Q01, Q02, Q05, J07, J09`。核对一发一收、同向不重叠、关闭已有进度、销毁不交付本轮元数据、纯 total 被组合层过滤。交接给 DOC01：`*_some` 取得进展即返，默认组合接收可能等待填满；错误可伴随累计条数，未提交不代表 payload 回滚。发现与实码不符的承诺退具体入口，不修改预期迎合结果。
