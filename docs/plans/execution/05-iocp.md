# 05 · Windows IOCP 原语

M1，前置 [A](03-async.md) 和本平台 W、V。[符号与运行规则](README.md)。只改 `detail/win_iocp/win_iocp_mmsg_op.hpp`、`win_iocp_mmsg_service.hpp`、`impl/win_iocp_mmsg_service.ipp`。读 `detail/win_iocp_operation.hpp`、`detail/win_iocp_socket_service.hpp::async_receive_from`、`detail/win_iocp_socket_service_base.hpp::iocp_op_cancellation`、`detail/impl/win_iocp_socket_service_base.ipp::start_*_op`、`detail/impl/socket_ops.ipp::complete_iocp_*`。

**只有两个完成来源**：`ready` 代表发起阶段就已得到的整轮结果，`slot0` 代表零进度阻塞后交给内核的单包。不能根据 `bytes==0` 猜测来源。完成路径禁止访问 `impl`、socket 句柄或发起第二次 I/O。

## `win_iocp_mmsg_op<K,M,Handler,E> final : public A::operation`

原生 IOCP `operation` 已是 OVERLAPPED，不能再嵌一个自行提交的 OVERLAPPED。类成员：

```cpp
enum class phase { ready, slot0 };
phase phase_ = phase::ready;
outcome ready_{};
span<M> msgs_;
batch_result<K> results_;
SO::weak_cancel_token_type cancel_token_;
SO::state_type state_;
N slot0_capacity_ = 0;
int slot0_addrlen_ = 0;
// Handler handler_; A::handler_work<Handler,E> work_; + op::ptr
```

没有 `SOCKET`、`impl*`、`service*`、view、临时 `WSABUF*` 或发起栈引用。`state_` 仅用于连接接收的错误归一化。地址写入 `results_.slots[0].source`；`slot0_addrlen_` 本身也必须活到完成。

- 构造 `(span<M> msgs,SO::weak_cancel_token_type weak,SO::state_type state,Handler& h,const E& ex)`：基类接 `&本类::do_complete`；弱令牌从 `impl.cancel_token_` **弱引用**构造，不能延长旧实例生命。状态在 `ensure_native` 后快照。
- `set_ready(outcome r)`：保存已验证的批量结果，不写描述符；包括校验失败和空批。`arm_slot0(N capacity)`：只在 `would_block && count==0` 时，切换 phase，截取 `msgs_.first(1)`，`results_.reset(1)` 丢弃其余项及溢出数组，记容量；`recv_from` 设 `slot0_addrlen_` 为私有 endpoint 的 capacity。切换后不可再重分配地址。
- `resolve(const EC& raw,N bytes) -> outcome`：ready 路径**忽略** IOCP 派发参数，直接返回 `ready_`。slot0 路径复制 `EC ec=raw`，先记录 `WSAEMSGSIZE/ERROR_MORE_DATA`，再调用下一段的归一化函数；错误返回 `(ec,0)`，不 resize。成功写第 0 个暂存结果，零字节仍是 `({},1)`，截断为槽容量、仅置 `message_truncated`，非截断取 bytes 并清 flags；只有 `recv_from` 调私有 `source.resize(slot0_addrlen_)`。
- `send/send_to` 用 `SO::complete_iocp_send(cancel_token_,ec)`；`recv_from` 用 `SO::complete_iocp_recvfrom(cancel_token_,ec)`；`recv` 用 `SO::complete_iocp_recv(state_,cancel_token_,slot0_capacity_==0,ec,bytes)`。弱令牌过期不能把**已成功**的旧包改成取消，也不允许取新 socket 的状态。截断只用于接收。
- `commit(N k)`、`do_complete`、`do_immediate` 按 [A](03-async.md)。`owner==nullptr` 必须在 `resolve` 之前截断控制流，不能照搬原生 `win_iocp_socket_recvfrom_op` 的无条件 endpoint resize。`do_immediate` 仅处理 ready。

## `win_iocp_mmsg_service<P>` 的发起方法

以下是 detail Service 的内部成员模板，仅供 Service 和测试，不导出到 view。

1. `deliver_ready(Op* op,bool continuation,const E& ex)`：默认 `iocp_.post_immediate_completion(op,continuation)`，该入口自行记 work；若有显式 immediate executor，直接 `Op::do_immediate(op,continuation,&ex)`。只能二选一，不手工再 `work_started`。ready 不安装 `CancelIoEx` 对象。
2. `cancel_target(native_impl<P>& impl,Op* op,Slot& slot) -> A::operation*`：不连接时返回 op；否则 `return &slot.template emplace<native_start_access::cancellation>(impl.socket_,op);`。**这个返回地址**才是提交给原生启动函数的最后一个参数。取消代理由 slot 持有，`target_` 指向真实 op；`CancelIoEx(handle,this)` 的 this 必须与提交地址相等。不得调用 `CancelIoEx(handle,nullptr)`。对内核所有权生效期间不得清空或复用 slot。
3. `submit_slot0<K>(native_impl<P>& impl,Op& op,small_mmsg_list& list,A::operation* target)`：只取 `b=list.first(0)`、`n=list.layout[0].segments`。令 `dst=op.msgs_[0].destination`（仅 send_to），`src=op.results_.slots[0].source`（仅 recv_from）。通过 `(socket_svc_.*native_start_access::成员)(...)` 使用以下参数，**不使用 io_context 的 reactor**：

```cpp
send_to   (impl,b,n,dst.data(),static_cast<int>(dst.size()),0,target)
recv_from (impl,b,n,src.data(),0,&op.slot0_addrlen_,target)
send      (impl,b,n,0,false,target)
recv      (impl,b,n,0,false,target)
```

这里 `false` 是 `noop`，不是阻塞标志；UDP 零字节也要提交。`start_*_op` 已处理 `update_cancellation_thread_id`、work 和 `on_pending/on_completion`，即使同步返回错误也由其派发。WSABUF 描述符只需保持到调用返回，payload 和接收地址/地址长度需保持到完成。调用后不得再使用 op。

4. `async_some<K>` 依序执行：
   - `preflight`，仅 `limit>0` 时 `ensure_native`；若出错保留准确 ec，不进行批量尝试。按 A 分配 op，**先分配再造成报文进度**。`limit==0` 或 `ensure_native` 失败时 `p.p->set_ready({ec,0})`，紧接 `deliver_ready(release_op<Op>(p),continuation,io_ex)` 并立即返回。仅设置 ready 不算完成。
   - 否则用栈上 `small_mmsg_list list` 和 `op.results_` 调 [W](02-batch.md) 的 `try_batch`。只要有进度或错误不是阻塞，就 `set_ready(r)`、`deliver_ready(release_op<Op>(p),continuation,io_ex)`，立即返回。
   - 仅零进度阻塞走 `arm_slot0(list.layout[0].capacity)`，然后在 guard 仍持有 op 时 `target=cancel_target(...)`；准备抛异常按 A 销毁。保存 `raw=release_op<Op>(p)`，`submit_slot0<K>(impl,*raw,list,target)`，立即返回。**不能**把 `raw` 无条件当成最后一个参数。

## I · 任务与反例

I01–I04 只在受控 op 上测结果和销毁；I05 起用 Service。不能从测试手动完成已交内核的对象，不能让 `select_reactor` 或测试自己的异步等待污染检查。

- [ ] `I01` 实现构造、ready 和 A 的完成入口 → `ready.count=3`，模拟派发 bytes=999 仍回 3；`ready={bad_descriptor,0}` 不误报零字节包。
- [ ] `I02` 实现 `arm_slot0`、发送成功和错误归一化 → 初始 33 槽变为一槽，溢出释放；成功 bytes=0 回 1 条，取消回 0 条，无后续提交。
- [ ] `I03` 接收 Slot-0 → `raw` 分别输入两种截断码、普通成功、其他错误；`reported=0,capacity=4` 截断仍填 4。来源只在成功 commit 时改变。
- [ ] `I04` 经真实 `operation::destroy()` 测 ready 和 slot0 → `results_` 内有数据也不提交，用户回调计数 0，handler 捕获资源释放；测试 `complete` 作为正对照。
- [ ] `I05` 实现 `deliver_ready` → 在 context 上投递，默认发起栈不重入；不 run 直接析构只销毁；指定 immediate executor 时检查实际执行位置。
- [ ] `I06` 实现 `cancel_target` → 未连接返回原指针，连接返回不同代理且 `slot.has_handler()`；受控代理 `complete` 一次转交真实 op。在途取消另由 I09 验证。
  - <a id="i06-fx06"></a>**2026-12-18 · FX06 追补（待修，仅 Windows `tests/iocp_ops.cpp::run_i06`）**：`:529–549` 只比较地址和 `has_handler()`，最后直接 `raw->destroy()`，即使代理没有转发也能通过。
    - **补修**：保留未连接对照。连接组另按 I04 构造真实 `recv_op` 和记录 handler，预置 `set_ready({asio::error::bad_descriptor,0})`，用 `svc.cancel_target` 得到代理。只对这只**从未交给内核或调度器**的受控代理调用一次 `target->complete(&io, {}, 999)`；调用前按 `release_op` 移交真实 op，signal 覆盖整个测试。检查外部记录，必要时驱动 io。调用后不再解引用、销毁或手动释放真实 op 或代理；删除该分支原来的尾部 `raw->destroy()`。
    - **验证与预期**：跑 I04、I06、I09、J09。转交前 0 回调；转交后恰一次 `(bad_descriptor,0)`，不是模拟派发参数，且目标 op 已在回调前释放。检查无 `select_reactor`。不转交、重复完成或错误结果都不能通过。I09 和 J09 的真实在途操作仍只能由 Asio 派发。
  - [ ] `I06-R2` <a id="i06-r2"></a>**P1 · 只通过受控取消代理完成** · 前置：[S53](../flash-fix/08-fx06-r2.md#s53) · Windows · 仅 `tests/iocp_ops.cpp::run_i06` 连接组。
    - **问题与证据**：`:572–576` 手工清空 ptr，取得 `target` 后 `:606` 却执行 `raw->complete`。`W/I06:16` 虽报 `proxy forwarded once`，实际绕过 `A/detail/win_iocp_socket_service_base.hpp:659–665` 的 `o->target_->complete`。代理不转发也能绿。
    - **修法**：保留未连接组。连接组由 `op_t::ptr p` 持有 op，设 ready 为 `(bad_descriptor,0)`；`svc.cancel_target(impl,p.p,slot)` 后确认 `target!=nullptr && target!=p.p`、slot 有 handler、calls=0。之前失败交由 ptr 清理，不手动清空或 destroy。移交前记录是否为不同对象；执行 `(void)asio::mmsg::detail::release_op<op_t>(p)`，接着**仅一次** `target->complete(&io, {}, 999)`。此后不读写两个指针，不清 slot；signal 保活。仅此从未提交的合成样本可手动完成，绝不碰 I09/J09 在途对象。
    - **验证与预期**：先核查连接组实际调用接收者是 `target`，不存在 `raw->complete`、尾部 destroy 或手清 ptr。允许内联；必要时有界 `poll_one` 并排空，禁止用可能因未转发而永久持有 work 的无界 run 掩盖失败。跑 I04、I06、I09、J09；打印移交前 `distinct=1, calls=0`、入口调用次数、最终 `calls=1, ec=bad_descriptor, n=0, frees_at_call>=1`、无 select reactor。原始回调数与释放数从外部记录读取；只打印“转发成功”不算证据。
  - [ ] `I06-R3` <a id="i06-r3"></a>**P2 · 代理首次完成后继续有界排空** · 前置：[R2-53](../flash-fix/09-fx06-r3.md#r2-53) · Windows · 仅 `tests/iocp_ops.cpp::run_i06` 连接组与本 TU 测试 helper。
    - **问题与证据**：`:610–611` 已正确执行 `release_op` 后 `target->complete` 一次，`W:927–928` 得 `distinct=1`、`calls=1 ec=asio.system:10009 n=0 frees_at_call=1`。但 `:615–630` 的循环在首次回调后就退出，内联完成时一次也不 poll，不能发现已排队的第二次回调。
    - **修法**：提取有界驱动和“排空且恰一次”的判断，真实组和自检共享。即使已内联也要检查队列；需要时先 `restart()`，每轮只 `poll_one()`，有任务就继续，首次完成后还要观察队列为空。用 `steady_clock` 截止与次数上限限制循环，零完成、未排空或超限均失败，禁止无界 `run/poll`。报告驱动次数、排空标记、最终 calls/ec/n 和释放数，再判结果。
    - **验证与预期**：另建独立 io，用普通计数任务验证一次 post 可接受、两次 post 看到 2 并拒绝、初始计数 1 加一个 post 也拒绝。没有任务不得接受。绝不对代理重复 complete。跑 I04、I06、I09、J09；保留未连接对照，真实组仍仅手动调用一次从未提交的 `target`，之后不碰指针，排空后恰一次 `(bad_descriptor,0)`、释放早于回调、无 select reactor。
  - **[R3b](../flash-fix/10-fx06-r4.md#r3b) · I06-R3 代理与实测次数通过，仅退回排空 helper 和自检**：`W:970–976` 四组 calls 依次 `1/2/0/2`；连接组移交前 `distinct=1 calls=0`，之后 `polled=1 drained=1 calls=1 ec=asio.system:10009 n=0 frees_at_call=1`。保留 `tests/iocp_ops.cpp:731–732` 的 `release_op` 与唯一一次 `target->complete`，不重做代理。
  - [ ] `I06-R4` <a id="i06-r4"></a>**P2 · 每轮只驱动一个 handler，证明拒绝原因正确** · 前置：[R3b](../flash-fix/10-fx06-r4.md#r3b) · 仅 Windows · `tests/iocp_ops.cpp` 的 `i06_drain_bounded`、`i06_drain_ok`、`i06_drain_self_check` 与必要诊断。
    - **问题与证据（静态）**：`:536–549` 的 `poll_one()==0 && !io.stopped()` 分支仍调用 `io.poll()`。固定版 `asio/detail/impl/win_iocp_io_context.ipp:264–280` 在一次 `poll()` 内循环 `do_one`；虽不等待新 I/O，却绕过外层逐次预算。`:579,606–607` 的负例只查拒绝，超时、没排空也可误算为“观察到两次”。未观测到实际挂起。
    - **修法**：保留外层 `steady_clock` 截止与次数上限。每轮检查预算，必要时 `restart()`，只调用一次 `poll_one()`，计入 `polled` 并读取外部计数。处理了任务就继续；本测试独占 context、没有其他驱动者，只有返回 0 且 `io.stopped()` 才算排空。返回 0 仍有 work 则继续受限检查；超时或耗尽次数都不得标 `drained`。即使调用前已完成也至少观察一次。禁止 `poll()`、`run*()`、强制 `stop()` 伪造排空、重复 complete 或读写已移交指针。
    - **自检**：仍用独立 io 和普通计数任务。对 `one-post/two-posts/zero-posts/initial-1-plus-post` 同时验实际 calls=`1/2/0/2`、`polled>=1`、`drained=1 timed_out=0 cap_exceeded=0` 及接受/拒绝/拒绝/拒绝。另在独立 io 用 `make_work_guard` 暂持 work，不 post，初始 calls=1，给充足时间和 `cap=2`；返回后释放 guard，必须 `polled=2 calls=1 drained=0 timed_out=0 cap_exceeded=1` 且拒绝。该组专门覆盖旧 fallback，不动真实代理。逐例输出期望和实值，错因不符也让 `main` 非零。
    - **验证与预期**：按[单卡命令](../flash-fix/10-fx06-r4.md#capture)跑 `^mmsg[.](I04|I06|I09|J09)$`，4 项。逐分支确认无其他驱动调用。连接组 `distinct=1`、移交前调用 0，排空后恰 1 次 `(bad_descriptor,0)`、`frees_at_call>=1`、无 select reactor；未连接对照和真实 I09/J09 不变。不要锁死正式路径的 `polled` 次数。
  - **[R4-53](../flash-fix/11-fx06-r5.md#r4-53) · I06-R4 PASS**：`tests/iocp_ops.cpp:525–647,658–661,758–795,1075` 正式与自检只用 `poll_one()`，逐轮校验期限和预算，错误经 `main` 非零退出。`W:1014–1019` 五组自检 5/5：前四组 calls=`1/2/0/2`，持有 work 组 `polled=2 drained=0 timed_out=0 cap_exceeded=1 calls=1` 且拒绝。`W:1020–1021` 真实代理移交前 `distinct=1 calls=0`，完成后 `drained=1 calls=1 ec=asio.system:10009 n=0 frees_at_call=1`。R5 只复跑并索引，不改代理或 helper。
- [ ] `I07` 接 `submit_slot0<recv_from>` 和 `async_some<recv_from>` → 空批、非法 flags、未打开各回调一次；空读后异步投 1 包，收到 1；再测预排队 16 包一次完成 16。对比真实截断的两条路径，检查来源和前缀。
  - [ ] `I07-FA` <a id="i07-fa"></a>**P1-01b · IOCP service 真实截断双路径** · 前置 [J03-FA](08-acceptance.md#j03-fa) · 仅 Windows · 仅 `tests/iocp_ops.cpp::run_i07`。
    - **问题与证据**：首轮 `:807–904` 只有空批、非法 flags、关闭、普通挂起和 16 包预投，`W:1030` 是该进程的启动记录。I03 的人工错误码没有经过真实 Winsock 收包，不能证明截断前缀及来源正确。
    - **修法**：在原组之后增加 `queued-trunc` 和 `pending-trunc`，可用函数内 lambda 按组各建新 io 和动态绑定的两只 socket。沿用 `obj_of(r).get_implementation()`、`record_state/recording_handler`，从新 io 取 service，真实调用 `svc.async_some<kind::recv_from>`，不要复用原先已关闭的 receiver 或旧 service。每组一槽 4 字节，来源预填错误哨兵；预投组先核 9 字节已可读再发起，挂起组空队列先发起后 `post` 发 9 字节。两组用不同可辨前缀。先核原生发送结果，保留默认 IOCP 派发，不手动 `complete`、不改 `hEvent`、不取完成包。
    - **验证与预期**：按[共用验证](../flash-final.md#repair)核 `mmsg.I07`，Debug、Release 各两组均发起栈 0、最终 1 次 `(ok,1)`，bytes=4、flags 精确为 `message_truncated`、前四字节和完整来源相符，无 `select_reactor`。逐组输出并非零拒绝错前缀或错地址；保留原五组。Linux 不注册 I07，不以 J03 代测。
  - **[FINAL-R2 · I07-FA 功能 PASS](../flash-final.md#r2-review)**：E `:905–1068` 已独立驱动预投与挂起两个真实 IOCP service 操作，前缀、来源及无 `select_reactor` 均有非零出口。
  - [ ] `I07-FA3` <a id="i07-fa3"></a>**P2-02 · IOCP 两条截断路径分别报告实际值** · 前置 [J03-FA3](08-acceptance.md#j03-fa3) · 仅 Windows · 仅 `tests/iocp_ops.cpp::run_i07`。
    - **问题与证据**：E `:1070–1074` 离开 `io2/io3` 作用域后固定打印两组成功值（W1042），看不到实际地址、flags 或完成次数。`:948–953,1028–1033` 即使只错次数也只报 ec 和条数。
    - **修法**：移除固定汇总。保留原五组和两个新场景的调用顺序。在各自作用域内保存发起后的 `state.calls`，`run()` 后从 `state`、`msgs[0]`、4 字节存储和原有 `has_service` 查询结果打印实值及期望。打印实际发送长度、回调次数、ec、条数、槽长度、flags 数值、前缀、实际与发送方完整端点，失败时明确指出不符字段。不得改动代理、事件、派发机制或重复投递。
    - **验证与预期**：按[FA3 共用验证](../flash-final.md#r3-repair)核 `mmsg.I07`。Windows 两配置各见 `queued-trunc`、`pending-trunc`，均发 9 字节、`0→1` 次、`(ok,1)`、长度 4、`message_truncated`、端点匹配、无 select reactor；前缀分别为 `queu`、`pend`。下一张 [G04-FA3](07-algorithms.md#g04-fa3)。
  - **[FINAL-R3 · I07-FA3 功能 PASS](../flash-final.md#r3-review)**：W1057–1058 两条 IOCP 路径分别收到 `queu`、`pend`，来源、长度、flags 和派发均正确。只退含 NUL 的前缀显示。
  - [ ] `I07-FA4` <a id="i07-fa4"></a>**P2-03 · IOCP 错前缀也要显示全部有效字节** · 前置 [C05-FA4](06-connected.md#c05-fa4) · 仅 Windows · 仅 `tests/iocp_ops.cpp::run_i07`。
    - **问题与证据**：R3 `:959–971,1001–1005,1055–1067,1104–1108` 摘要用 `%s` 输出原始四字节串，错误分支用 `%.4s` 打印存储。精度只是上限，遇到 NUL 仍提前结束；当实际长度不足 4 时也不应把未写入字节算作包内容。
    - **修法**：仅在两个截断场景共用函数内有界字节显示 lambda。各自完成后按 `bytes` 与 `storage.size()` 的较小值生成可打印前缀，摘要及失败分支复用它，独立保留 `bytes`、原始前缀比较及非零失败码。不得改原五组、service、事件、代理或 `has_service` 查询次数。
    - **验证与预期**：按[FA4 共用验证](../flash-final.md#r4-repair)核 Windows Debug、Release 的 `mmsg.I07`。预投、挂起均发 9 收 4、`0→1`、`(ok,1)`、平台截断标记、来源匹配、`select_reactor=0`，实际前缀分别 `queu`、`pend`。静态推演 `71 00 65 75` 应保留 `0x00` 和 `eu`，错前缀仍非零退出；长度为 2 时只显示两字节。下一张 [G04-FA4](07-algorithms.md#g04-fa4)。
  - **[FINAL-R4 · I07-FA4 PASS](../flash-final.md#r4-review)**：F 仅 Windows，Debug、Release 均见 W1057–1058。预投、挂起分别显示 `q,u,e,u`、`p,e,n,d`；均发 9 收 4、`0→1`、`(ok,1)`、flags=32768、来源匹配、`select_reactor=0`。`tests/iocp_ops.cpp:908–924,978,1075` 按长度和容量限界。静态推演：`71 00 65 75` 显示 `q,0x00,e,u`，长度 2 时仅显示两字节；`:1020–1024,1124–1128` 比较原始前缀，错误分别返回 27、36。
- [ ] `I08` 接 `submit_slot0<send_to>` 和 `async_some<send_to>` → 真实预投递多包，两个原生接收端验证；用内部提交函数交一包到 IOCP 独立覆盖重叠发送，不能声称自然命中过 `would_block`。
- [ ] `I09` 通过 signal 取消真实挂起读 → 先不发包，必须限时收到一次 `(operation_aborted,0)`；再投喂一包新读正常收取。全过程 `!asio::has_service<A::select_reactor>(io)`。回 [U](03-async.md)。
