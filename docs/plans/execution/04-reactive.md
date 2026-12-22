# 04 · Linux / Android epoll 原语

M1，前置 [A](03-async.md) 和本平台 P、V。[符号与运行规则](README.md)。只改 `detail/reactive/reactive_mmsg_op.hpp`、`reactive_mmsg_service.hpp`、`impl/reactive_mmsg_service.ipp`。参考 `detail/reactor_op.hpp`、`detail/reactive_socket_{recvfrom,sendto}_op.hpp`、`detail/reactive_socket_service.hpp::async_send_to/async_receive_from`、`detail/reactive_socket_service_base.hpp::start_op` 和 `detail/impl/epoll_reactor.ipp::start_op/cancel_ops_by_key`。

## `reactive_mmsg_op_base<K,M> : public A::reactor_op`

不依赖 Handler。继承的 `ec_` 是最终错误，`cancellation_key_` 属于 reactor；借用 `bytes_transferred_` **只存条数**。新增 `A::socket_type socket_`（只借值，不拥有、不关闭）、`span<M> msgs_`、`batch_result<K> results_`。不保存 service、`impl&`、view 或系统数组。

```cpp
reactive_mmsg_op_base(A::socket_type s, span<M> msgs, func_type complete);
static A::reactor_op::status do_perform(A::reactor_op* base);
outcome resolve(const EC&, N) const;
void commit(N k);
```

- 构造调用 `A::reactor_op(EC{},&reactive_mmsg_op_base::do_perform,complete)`。`func_type` 是原生 operation 的 protected 类型，只在派生类内使用。
- `do_perform` 从真实基类指针恢复本对象，建立局部 `small_mmsg_list`，调用 [02](02-batch.md) 的 `try_batch<K>(socket_,msgs_,list,results_)`。每次尝试都覆盖 `ec_` 和计数。阻塞时计数为 0，返回 `not_done`；下次成功必须清掉旧错误。其他错误置 `ec_`、0，返回 `done`。`k>0` 必须清错、保存 k、返回 `done`。不循环凑满，不返回 `done_and_exhausted`，不改 reactor 私有 `try_speculative_`。
- `resolve` 返回 `{ec_,bytes_transferred_}`，忽略 scheduler 传入的两个参数。取消时 reactor 可直接覆盖 `ec_`，不从上次尝试的缓存读错。`commit` 仅调用 `results_.commit(msgs_,k)`。不得在 `do_perform` 中写描述符结果或调用用户代码；payload 由系统直接写入。

## `reactive_mmsg_op<K,M,Handler,E> final : public reactive_mmsg_op_base<K,M>`

`reactive_mmsg_op(A::socket_type s,span<M> msgs,Handler& h,const E& ex)` 把 `&本类::do_complete` 交给基类，随后构造 handler、work。实现 [A](03-async.md) 规定的类型别名、分配宏、`do_complete/do_immediate`，复用基类 `resolve/commit`。没有额外队列、虚函数或 handler 副本。

## `reactive_mmsg_service<P>` 的发起方法

在 [V](01-object.md) 已定义的内部 Service 中添加以下成员模板和 `async_some<K>` 的定义。前三个是 detail Service 的 public 内部接口（可独立测试），不得导出到 view：

1. `op_type<K>() -> int`：接收 `A::reactor::read_op`，发送 `write_op`；同一值同时用于注册取消和 `do_start_op`。`flags!=0` 已被拒绝，没有 except_op。
2. `arm_cancel<K>(native_impl<P>& impl,Op& op,Slot& slot)`：未连接不处理。否则 `op.cancellation_key_ = &slot.template emplace<native_start_access::cancellation>(&reactor_,&impl.reactor_data_,impl.socket_,op_type<K>())`。使用 slot 内对象地址作为 key，绝不能传 `&op`，也不调用 `socket.cancel()` 模拟单操作取消。
3. `start<K>(native_impl<P>& impl,Op* op,bool continuation,bool noop,const E& ex)`：选好回调后调用下面这一个原生入口。`noop` 仅用于预检早退（`ec_` 已设置，计数 0），不能把容量 0 的数据报当 noop。`needs_non_blocking=false` 是因为所有真实尝试自己传 `MSG_DONTWAIT`。

```cpp
(socket_svc_.*native_start_access::start)(
    impl, op_type<K>(), op, continuation,
    true, noop, false, on_immediate, immediate_arg);
```

`on_immediate` 精确为 `void (*)(A::operation*,bool,const void*)`。默认用 `&A::reactor::call_post_immediate_completion` 和 `&reactor_`；自定义用 `&Op::do_immediate` 和 `&ex`。原生只在启动栈内消费 `immediate_arg`。没有挂起时也不能再补一次 post。

4. `async_some<K>` 按 A 组查询、分配，设置 `p.p->ec_=step.ec`；非 noop 才 `arm_cancel`，最后 `start<K>(impl,release_op<Op>(p),continuation,step.limit==0,io_ex)`，立即返回。无 fd 注册、线程或 `poll`。挂起后 `cancel/close` 由原 socket 对同一份 `reactor_data_` 生效。

## R · 任务与反例

R01–R03 直接用真实 reactor 基类接口在受控测试中驱动，未移交的对象由测试负责销毁；R04 起从原 impl 调真实 Service，已经移交的 op 绝不能再由测试手工完成。

- [ ] `R01` 写 base 构造和 `do_perform` 的接收分支 → 测试派生类提供空完成函数；空队列 `perform()==not_done`，投喂 1 包后同一对象返回 `done`、清错、计数 1，用户元数据仍是哨兵。
- [ ] `R02` 接发送及 `resolve/commit` → 两包实际到达，调 `resolve({},999)` 仍为 2，commit 只写两项；非法 fd 返回 `done,bad_descriptor,0`。
- [ ] `R03` 完成 handler 派生层 → 真实分配的 op 先成功 `perform` 再 `destroy()`，不提交元数据、不回调；另一只正常 `complete` 在 handler 执行前已释放。
- [ ] `R04` 实现 `op_type/arm_cancel` → 未连接 key 为空；已连接时测试 slot 的 `emplace<T>` 转发到真实 slot、记录返回对象地址并原样返回 `T&`，校验 key 等于该地址，读写类型不同；不要向测试栈伪造 reactor 队列。
- [ ] `R05` 实现 `start` 的两种回调选择 → 测试中构造 op 交给 `service.start`，走原生 `do_start_op` 的 noop/预排队两分支，默认不重入，显式 executor 收到完成。
  - <a id="r05-fx06"></a>**2026-12-18 · FX06 追补（待修，仅 Linux `tests/reactive_ops.cpp::run_r05`）**：`:358–425` 只跑默认 noop 和空读后送包；后者不是预排队。R07 的显式发送不能代替本卡的直接接收 `start`。
    - **补修**：保留空读后唤醒对照。按默认/显式 immediate × noop/已预投一包建立四个独立场景。用稳定局部 `io_ex` 和真实 `reactive_mmsg_op`，显式组绑定 `other.get_executor()`，经 `release_op` 交 `svc.start<kind::recv_from>` 一次。noop 预设 `invalid_argument`；预投组发可识别包并确认可读后才 start。交出后不手动完成或读 op。
    - **验证与预期**：从两个 context 外发起，按 [FL05](../flash-fix/03-lifetime.md#fl05) 有界交替驱动并排空，记录发起栈和两个 executor 的 `running_in_this_thread()`。默认不重入、仅在 io；显式仅在 other。noop 一次 `(invalid_argument,0)` 且不写回，预投一次 `({},1)` 且内容、来源、长度正确。原生 AArch64 跑 R05–R07、T10；仅交叉编译不签运行。
  - **S53 · 已通过部分**：`L/R05:16–19` 四组发起栈均 0，默认在 io、显式在 other；noop `(asio.system:22,0)` 且保留哨兵，预投 `(ok,1)` 写入 4 字节。保留这四组。
  - [ ] `R05-R2` <a id="r05-r2"></a>**P2 · 恢复直接 start 挂起对照，检查排空后恰一次** · 前置：[S53](../flash-fix/08-fx06-r2.md#s53) · Linux AArch64 · 仅 `tests/reactive_ops.cpp::run_r05`。
    - **问题与证据**：`:380–395` 到首次回调即退出，已排队的第二次完成可能漏检；`:400–576` 仅有四组。`:580–609` 的 R06 经 `async_some`，不能代替原来直接调用 `start` 的唤醒对照。
    - **修法**：四组之外独立建第五组 default-pending。空队列、非 noop、稳定 `io_ex`，真实 `recv_from` op 只经 `release_op` 交 `svc.start` 一次；返回后 calls=0，非阻塞试驱动仍为 0，再 post 唯一包。五组共用有截止时间的驱动：交替 restart 已 stopped 的 context 并 `poll_one`，收到首次回调后继续至两边均无可执行任务；多回调或到期未完成/无法排空立即失败，禁止无界 run、手动完成或访问已交出 op。
    - **验证与预期**：跑 R05–R07、T10。四组保持原结果；第五组先挂起，后在 io 一次 `(ok,1)`、payload/长度/来源正确。输出发起/初次完成/排空后次数 `0/1/1`。用普通 post 两个记数任务自检驱动能看见第二次并拒绝，不能重复完成真实 op。
  - **[R2-53](../flash-fix/09-fx06-r3.md#r2-53) · R05-R2 PASS**：`L:912–922` 保留四组立即完成及直接 `start` 的第五组真实挂起唤醒，排空后一次；双 post 对照可发现第二次。Windows I06 仅借鉴计数对照，不共改此文件。
- [ ] `R06` 接 `async_some<recv_from>` → Service 先挂起再发包，驱动 `io_context` 唤醒；再次投喂一批，分两轮小槽读取，剩余包不依赖下一次边缘通知。
- [ ] `R07` 接 `async_some<send_to>` → 验证两包一次异步完成；错误 flags 走 noop，原生接收端读不到额外包；分别运行默认和定制 immediate executor。
- [ ] `R08` 验证取消和销毁 → 已挂起读用 `cancellation_signal` 精确得到 `operation_aborted,0`，再挂起一次不发包直接销毁 context，不回调、不泄漏。回 [U](03-async.md)。
  - <a id="r08-fx06"></a>**2026-12-18 · FX06 追补（待修，仅 Linux `tests/reactive_ops.cpp::run_r08`，需 [FL04](../flash-fix/03-lifetime.md#fl04) 追补）**：`:622–640` 缓冲和描述符先于 `local_io` 析构，外侧只查调用次数，无法发现泄漏或停机时提交。
    - **补修**：保留真实 signal 取消正例，另建独立 abandon 组。外层保存日志、资源析构次数、缓冲、描述符和非零三字段快照；内层以绑定跟踪 allocator 的 handler 调用真实 `local_svc.async_some<recv_from>`。发起后放弃测试方资源引用，确认目标 op 仍活跃、回调 0，随后不发包、不 cancel、不 run，退出整个内层。
    - **验证与预期**：原生 AArch64 跑 R03、R05、R08、J06、T11。取消组一次 `(operation_aborted,0)`；销毁组 0 回调、三字段未动、至少一次目标分配、全部释放、资源析构恰一次。空日志或只检查 `alive==0` 不合格。
  - **[S53](../flash-fix/08-fx06-r2.md#s53) · PASS（Linux AArch64，免改）**：`L/R08:16–18` 取消一次 `(asio.system:125,0)`；abandon 目标序号 1，发起后活跃、退出后释放、总活跃 0、回调 0、析构 1，三字段 `(777,55,9999)` 不变。`reactive_ops.cpp:810–925` 外层存储及快照正确。新候选随 FX04-R2 回归，不复写本用例。
