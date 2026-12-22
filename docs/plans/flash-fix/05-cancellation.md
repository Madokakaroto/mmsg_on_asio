# FQ · 取消、关闭与已完成前缀

[执行入口](README.md) · [组合算法合同](../execution/07-algorithms.md)。本组只改 `tests/composed_loopback.cpp`，可复用 FL04 的 `tests/support.hpp`。公共组合 API + 默认 immediate + 单线程 `io_context`。每个子场景独立建 socket、signal、handler、进度记录和描述符。禁止用 Windows 原语观察器穿过组合层，禁止把 socket 级 cancel 当成单操作取消。

通用记录：`events` 保存 `condition(total)`、`emit(type)`、投包、完成及条数；`emit` 记实际类型和次数，**同时调用真实 `sig.emit(type)`**，发射前确认父 slot 已安装 handler。用 `bind_cancellation_slot(sig.slot(), handler)` 发起，发射和完成串行。检查首项和尾项的 payload、bytes、flags、source 时只看属于调用方且已可读的部分。用 CTest 最终超时兜底，不把超时记成 `operation_aborted`。

<a id="fq01"></a>
- [ ] `FQ01` **Q01：零进度挂起时真正发纯 total** · 前置：FL03。
  - **问题**：第一组没有信号，结果只是普通收包成功；无法验证组合层过滤。
  - **证据**：[VFY10](../../reviews/2026-12-17-flash-review.md#vfy10)，`run_q01:75–103` 传普通 `handler{&st}`。同文件 `:105–131` 才有 partial/terminal。
  - **修法**：三种类型各建一组两槽空读。确认已发起且 0 回调，**在发包前**发且只发该类型。纯 `total` 后才 post 发送两个不同非空包；partial、terminal 组保持无包。不要使用 `all` 或混合位掩码。保存两个接收槽的原始哨兵。
  - **验证**：跑 Q01、J05、G08。核对每组绑定有效、实际 emit=1、顺序和最后调用次数。J05 原语能响应 total 是反向对照；G08 对照父信号和过滤后的子 slot。没有 emit 的轨迹必须判失败。
  - **预期**：组合层 total 组只成功一次 `({},2)`，两包按序；partial、terminal 各一次 `(operation_aborted,0)`，元数据未动。J05 原语的 total 仍为 `(operation_aborted,0)`。

<a id="fq02"></a>
- [ ] `FQ02` **Q02：先提交一条并发起第二轮，再发取消** · 前置：FQ01。
  - **问题**：原来在 `io.run()` 前 emit，只能证明首轮完成尚未派发时收到取消；第二轮可能根本没发起。
  - **证据**：[VFY10](../../reviews/2026-12-17-flash-review.md#vfy10)，`run_q02:137–209` 的 total 组无 signal，另两组 `sig.emit` 在 `io.run()` 前。
  - **修法**：三组均只预投 `'a'`，用每轮返回 1 的条件记录 total。看到 `total==1` 时只向同一 `io` **post** 一次发射动作，然后返回 1；禁止条件内同步 emit。默认 immediate 下状态机在 post 的动作执行前已发起第二轮。动作入口核对 `calls==0`、第一项完整、第二包尚未发送，再 emit。纯 total 组随后另 post 发送 `'b'`；另两组不发第二包。用单独标记防止误排两次。
  - **验证**：跑 Q02、Q01、G08；必须观察 `condition(0) → condition(1) → posted emit → 最终完成`，每组 emit 一次。partial/terminal 的尾项哨兵必须非零且来源不同；必要时用 FL04 的分配记录辅证第二次发起，不能用 sleep。
  - **预期**：total 得 `({},2)` 和 `'a','b'`；partial、terminal 各得 `(operation_aborted,1)`，首项保留，尾项未提交。提前 emit 即使同样返回 1，也会因轨迹不符失败。
  - **2026-12-18 · FX06 追补（待修，另需 FL04 追补）**：`tests/composed_loopback.cpp:339–418` 已改成 post，但只查条件和最终回调的相对顺序。若第二轮也被延迟到 emit 之后，仍可能得到 `(operation_aborted,1)`；total 组当前还在 emit 动作内同步发包。
    1. **记录两轮**：`run_q02` 各组用独立外层日志、signal、状态和接收数组。绑定 FL04 allocator，保留父 slot。在 `condition(1)` 记录 `next_seq_number()` 后只 post 一次发射动作并返回 1。不要在条件内直接发信号，也不要拿普通 post 的分配冒充第二轮。
    2. **在 emit 之前判定**：动作入口必须为最终回调 0、首项 `a` 已提交且长度 1、flags=0、来源正确、尚未发 `b`；第一轮目标已释放，序号下界之后恰有新的活跃接收 op。任一不符，记失败并安全停止、清理，不能继续 emit 后按最终返回值算通过。纯 total 在 emit 后另 post 一次发送 `b`；其他两组不发。
    - **验证与预期**：给检查函数输入只有第一轮、只有调度分配、第二轮已释放的记录，均应拒绝。双端跑 Q02、Q01、G08、Q07。报告两轮序号及 `condition(0) → condition(1) → 第二轮在途 → emit一次 → [仅total发b] → 完成一次`；核对原定三组结果、尾哨兵和最终分配配平。
  - **S53 · 已通过部分**：`W/Q02:16–27`、`L/Q02:16–27` 三组发射前 calls=0、首项已提交、b 未发、序号 `1→2`、活跃目标 1；emit 各一次。total 成功 2，partial/terminal 均取消并保留 1（Windows 995，Linux 125），最终活跃 0。保留真实调度顺序。
  - [ ] `FQ02-R2` <a id="fq02-r2"></a>**P2 · 让坏日志经过真正的事件扫描** · 前置：S53 的类型化日志及过滤子 slot · 双端 · 仅 `tests/composed_loopback.cpp` 的 Q02 及本 TU helper。
    - **问题与证据**：`:342–350` 自检只传布尔值；`:412–435` 扫描 `target/freed/seq` 的逻辑未被它覆盖。若把调度事件算作第二轮，自检仍会绿。
    - **修法**：提取纯函数 `inspect_rounds(events,first_seq,floor)`，输入原始 `allocation_event` 快照，返回首序号是否确实存在且已释放、活跃目标数、唯一新目标序号和判定。只计 target，需 `first_seq < floor`，唯一活跃目标序号 `>=floor`。真实 post 入口只调用该函数一次，再结合 calls、首项、b 未发的原条件决定是否 emit；失败保留快照、停止并正常清理。不可假定序号恰为 1/2 或地址不同。
    - **验证与预期**：用同一个函数喂首轮缺失/未释放、只有已释放首轮、首轮后只有调度、第二轮已释放、活跃目标早于下界、两个活跃目标，均拒绝；首轮已释放、夹调度事件、同址新序号活跃应通过。跑 Q02、Q01、G08、Q07，逐样本输出判定和序号，实测结果同上，total 仍在 emit 后另 post 发 b。
  - **[R2-53](09-fx06-r3.md#r2-53) · FQ02-R2 PASS**：`W:754–777`、`L:746–769` 原始事件扫描自检 11/11；发射前首轮已释放、唯一新目标活跃，total 成功 2 条，partial/terminal 取消且保留 1 条。真实路径和自检共用 `inspect_rounds`。

<a id="fq03"></a>
- [ ] `FQ03` **Q03：在续轮检查前让重开后的新包已可读** · 前置：FQ02 · Windows 增强；Linux 保留 close-only。
  - **问题**：新包晚于旧操作返回，无法在原窗口内区分错误续读。
  - **证据**：[VFY11](../../reviews/2026-12-17-flash-review.md#vfy11)，`run_q03:265–289` 的 `'z'` 在 `io2.run()` 后才投递。
  - **修法**：保留公共只 close 场景。Windows 组第 1 条已消费的条件回调内，同步执行 `close/open/bind`，立刻用不同发送方发 `'z'` 到新端口，有限期非消费确认可读，记录 `injected_before_return=true` 后返回 1。不能 post 到下一轮之后。不要在此调用 FJ03，也不要让旧 view 再发起外部操作。
  - **验证**：跑 Q03、G03。最终检查注入标志、第一槽来源与内容、第二槽哨兵；Windows 原生非阻塞取回 `'z'` 并核实新来源。Linux 不要求识别同址重开，只检查关闭。
  - **预期**：旧组合操作完成一次 `(operation_aborted,1)`，新包仍留在新 socket。与 FJ05 的旧**原语**成功 `({},1)` 有意不同。

<a id="fq04"></a>
- [ ] `FQ04` **Q04：验证读写各自的取消结果和对端实收内容** · 前置：FQ02。
  - **问题**：反向分支只看读，不看应已取消的写；两个方向没有同时绑定独立信号。
  - **证据**：[VFY12](../../reviews/2026-12-17-flash-review.md#vfy12)，`run_q04:310–402`，`write_st` 写入后未被判定。
  - **修法**：每组读写各自绑定 `read_sig`、`write_sig`，各自记录状态，发送每轮限 1。第一组只取消挂起读，对端核对 `a1,a2,a3`。第二组读先挂起，写条件看到 1 时**同步**只发 write partial 并返回 1；对端用原生异步读首包 `x1` 再回送，避免唯一 worker 阻塞。所有操作完成后对端非阻塞探测多余包，不能靠取消整只 socket。
  - **验证**：跑 Q04、Q02、G12。两组都查两个完成次数、精确 ec/n、发射方和次数；反向核对未发送槽的 bytes 哨兵、读到的回送内容以及对端无 `y2`。
  - **预期**：第一组读 `(operation_aborted,0)`、写 `({},3)`；第二组写 `(operation_aborted,1)`、读 `({},1)`。这是轮间取消，不证明内核阻塞写被取消。

<a id="fq05"></a>
- [ ] `FQ05` **Q07：第二轮挂起时销毁，保留首项并验证回收** · 前置：FQ02、FL04。
  - **问题**：未计量分配和尾 flags；无期限忙等可能只给出进程超时，缺少到达第二轮的证据。
  - **证据**：[VFY13](../../reviews/2026-12-17-flash-review.md#vfy13)，`run_q07:730–775` 的 `while (!first_done.load())` 及最后几项断言。
  - **修法**：外层持计数 allocator、资源、描述符、源地址快照和状态，内层建 io/socket。首包预投，轮限 1；条件看到 1 后 post 停机动作再返回 1。动作中确认首项已提交、仍有在途 op、无最终回调，再 `io.stop()`；单线程运行，停止后不 restart 直接退出内层。去掉 runner 和忙等；未到达停机动作时有限期 watchdog 标记失败并停止。
  - **验证**：跑 Q07、J06、T11。检查事件顺序、停机时存在活跃分配、销毁后全部配平、捕获资源释放一次；逐项检查首包长度、flags、来源和内容及尾项的三字段。
  - **预期**：第一项已提交且不回滚，第二项不提交，外层 0 回调。早停、未发第二轮、泄漏或通过正常取消完成来冒充 abandon 均失败。
