# 07 · M3 组合算法

前置 [T](06-connected.md) 完成并获 M3 授权。[符号与执行规则](README.md)。参考 `completion_condition.hpp`、`impl/write.hpp` 的 `write_op/start_write_op/initiate_async_write/associator`、`impl/read.hpp`、`detail/base_from_{cancellation_state,completion_cond}.hpp`、`immediate.hpp`。复用它们的 handler 协议，不用面向字节的 `consuming_buffers`。

## 公共 API：八个名字，固定重载规则

声明放 `sendmmsg.hpp`、`recvmmsg.hpp`，相应 `impl/sendmmsg.hpp`、`impl/recvmmsg.hpp` 始终包含模板定义。`mmsg.hpp` 包含两组。定义放 `namespace asio { ASIO_INLINE_NAMESPACE_BEGIN ... ASIO_INLINE_NAMESPACE_END }`；在 `namespace asio::mmsg` 对八个名字分别 `using ::asio::名字`，不创建第二个函数体。内部调用明确限定。

- `sendmmsg_to / async_sendmmsg_to` → `kind::send_to` → `view.[async_]sendmmsg_to_some`
- `recvmmsg_from / async_recvmmsg_from` → `kind::recv_from` → `view.[async_]recvmmsg_from_some`
- `sendmmsg / async_sendmmsg` → `kind::send` → `view.[async_]sendmmsg_some`
- `recvmmsg / async_recvmmsg` → `kind::recv` → `view.[async_]recvmmsg_some`

下面的 `V` 是 `basic_mmsg_socket_view<P,E>` **按值**，不是任意 socket 或引用。`C` 为完成条件值，`Token` 默认 `asio::default_completion_token_t<E>`。每个同步名字完整展开八种形式，异步名字四种（token 可省略）：

```cpp
N name(V v, R&& r);
N name(V v, R&& r, EC& ec);
N name(V v, R&& r, F f);
N name(V v, R&& r, F f, EC& ec);
N name(V v, R&& r, C cond);
N name(V v, R&& r, C cond, EC& ec);
N name(V v, R&& r, F f, C cond);
N name(V v, R&& r, F f, C cond, EC& ec);

decltype(auto) async_name(V v, R&& r, Token&& t = Token{});
decltype(auto) async_name(V v, R&& r, F f, Token&& t = Token{});
decltype(auto) async_name(V v, R&& r, C cond, Token&& t = Token{});
decltype(auto) async_name(V v, R&& r, F f, C cond, Token&& t = Token{});
```

全部约束 `message_range<K,P,R>`；条件要求 `asio::is_completion_condition<std::decay_t<C>>::value`，返回 `size_t` 或兼容的 bool。token 要求 `asio::completion_token_for<Token,Sig>`，短式不把整数 flags 或 condition 当 token；若对象同时符合条件和 token，短式优先条件，显式传 `transfer_all(),token` 消歧。缺省 flags=0，条件 `transfer_all()`；抛异常重载经 ec 版后 `A::throw_error`。所有转发保留 R 的值类别，只有最完整重载归一化为 `span<M>`。`async_*` 返回 `async_initiate` 的真实结果。

## `detail/composed.hpp`：两条路径共用的推进规则

1. `N step_size(N limit,N remaining) noexcept`：只取 `min(limit,remaining,max_batch_size)`。同步 `limit=A::adapt_completion_condition_result(cond(ec,total))`；异步基类 `check_for_completion` **已经适配过**。`remaining` 来自 span，不作指针越界加法。
2. `batch_cursor<M>` 仅有 `span<M> remaining`、`N total=0`、`N offered=0`。`next(N limit) -> span<M>` 保存 offered 并返回 `remaining.first(offered)`；`consume(N k)` 要求 `k<=offered`，前移 `remaining.subspan(k)`、`total+=k`。不能按 offered 跳过部分完成。构造时保留原 span，测试直接驱动这个生产类，不为测试重写算法。
3. `round_guard`：epoll 空标记，IOCP 仅存 `SO::weak_cancel_token_type weak`。`view_access` 是 view 的组合层友元，静态 `snapshot(const V&) -> round_guard` 仅在**实际启动**时取弱令牌；`can_continue(const V&,const round_guard&) -> bool` 检查 `v.service_->is_open(*v.impl_)`，IOCP 再查 `!weak.expired()`。两后端 Service 加 `bool is_open(const implementation_type&) const` 转发给 `socket_svc_.is_open`。不持有强令牌，不凭数字句柄判身份。首轮由原语报 `bad_descriptor`，只有续轮报 `operation_aborted`。Linux 不承诺识别 close 后同址 reopen，借用合同禁止这种用法。
4. `call_some<K>(const V&,span<M>,F,EC&) -> N` 和 `call_async_some<K>(const V&,span<M>,F,Token&&) -> decltype(auto)` 按上面映射 `if constexpr` 调真实 view，**只发起一轮**。不查 service、不触碰系统调用。组合层没有新的底层 allocator 或 cancellation callback。
5. `run_batch<K>(V v,span<M> msgs,F f,C cond,EC& ec) -> N`：清旧 ec，非零 f 优先 `invalid_argument,0`；空范围返回 `{},0`。取 guard，初始 total=0。每次用条件计算 `next`，空切片立即结束。若已推进，发下一轮前检查 `can_continue`。调用 `call_some`，先 consume 实际 k；错误、耗尽或非空轮异常零进度立即停，后者防止忙循环。返回累计条数，不清除终止错误。条件返回 0 时即使 socket 关闭也不做 I/O。

## 异步模板：一个状态机，四种方向

`batch_op<K,V,M,C,Handler>` 公有继承 `A::base_from_cancellation_state<Handler>` 和 `A::base_from_completion_cond<C>`。只保留 `V view_`、`batch_cursor<M> cursor_`、`F flags_`、`round_guard guard_`、`bool first_`、`Handler handler_`。不另写读写两个循环。特化与 ADL 均针对实际类。

- `batch_op(V,span<M>,F,C& c,Handler& h)`：在移动 h 前构造取消基类 `(h,asio::enable_partial_cancellation())`，条件基类 `(c)`，保存 view 值、快照和 cursor，最后移动 h。保留移动构造；只有成员本来可复制时才允许复制，不要求 awaitable handler 可复制。
- `start()`：只执行一次。非法 flags、空范围、条件首轮为 0 时，`finish_immediately(EC)` 用 `asio::async_immediate(view_.get_executor(),A::bind_handler(std::move(handler_),ec,N{0}))` 完成。不能直接在发起栈调用 handler，不发空的底层 I/O。否则发第一轮。
- `advance(EC ec)`：`cursor_.next(this->check_for_completion(ec,cursor_.total))`；空切片按是否已发出过一轮选择 `finish_immediately` 或 `finish`。需续轮时检查 `this->cancelled()!=asio::cancellation_type::none` 和 `view_access::can_continue`，任一不允许则 `finish(operation_aborted)`。先把 view、切片和 flags 存到局部，再 `call_async_some<K>(v,part,f,std::move(*this))`，立即 return，不能再读已移走的成员。
- `operator()(EC ec,N k)` 是子操作 handler。设 `first_=false`，`cursor_.consume(k)`；有错误、无进度或已用尽直接 `finish(ec)`，否则按下一条续轮。`finish(EC ec)` 在既有完成上下文中仅一次 `std::move(handler_)(ec,cursor_.total)`。不得每轮都唤醒外层，也不能把成功收到零字节的 **k=1** 当成零进度。
- 默认 immediate 路径直接 `advance(ec)`。若 `!uses_default_immediate_v<Handler,typename V::executor_type>`，子操作可能连续内联：先取局部 `auto ex=view_.get_executor()`，`asio::post(ex,A::bind_handler(std::move(*this)))` 后立刻返回，以一次排队切断递归。无参 `operator()()` 仅供这次内部续轮，调用 `advance(EC{})`，不重复 consume。使用 binder0 保留关联 executor/allocator，不能改成丢失 strand 的普通 lambda。重新发起前仍需检查取消和关闭。
- `initiate_batch<K,V>` 只按值存 V，定义 `executor_type`、`get_executor() const noexcept`、`operator()(Handler&&,span<M>,F,C&&) const`。仿原生 `non_const_lvalue` 取得 handler 与条件的可移动左值，构造对应 decay 类型的 op 后调用 `start()`。公共完整重载先借用 span，再 `async_initiate<Token,Sig>(initiate_batch<K,V>{v},token,msgs,f,std::move(cond))`，延迟到真正启动才构造 op。
- `asio_handler_is_continuation(batch_op* o)` 在 op 所在命名空间，首轮 `first_=true` 时询问 `ASIO_VERSIONED_NAME(handler_cont_helpers)::is_continuation(o->handler_)`，续轮返回 true。`asio::associator<Associator,batch_op<...>,Default>` 继承 `Associator<Handler,Default>`，`get(const op&)` 和 `get(const op&,const Default&)` 均转发到 `handler_`；给必要的只读访问，不复制 handler。保留取消基类的 `get_cancellation_slot()`，不可直接把用户 slot 交给底层绕过过滤。

纯 `total` 不传下去；`terminal/partial` 对等待中的原语生效，保留已完成条数。`socket.cancel()` 只取消实际在途 I/O，不是持久的“禁止续轮”标记。`close` 在轮间由 guard 防御；完成与取消竞态中不撤销已经成功的包。

## G · 小任务，先内部再接公共重载

G01–G04、G07–G09 只改 `detail/composed.hpp`，G03 可加上述 view 友元和 Service 查询。公共卡只改对应方向的声明/实现和伞头。完整重载先写，转发重载不得重新实现循环。每个入口做带与不带 flags/条件的编译验证及列出的真实测试。

- [ ] `G01` 实现 `step_size` → 65536/12 得 12，65536/1500 得 1024，1/12 得 1，任一上限为 0 则 0。
- [ ] `G02` 实现 `batch_cursor` → 1500 完整消费得到 1024+476，另一次首轮只消费 3，下一轮起点必须是 `data()+3`。
  - [ ] `G02-R2` <a id="g02-r2"></a>**只补游标偏移实值** · 前置：[S53](../flash-fix/08-fx06-r2.md#s53) · 双端 · 仅 `tests/algorithms.cpp::run_g02`。
    - **问题与证据**：`:127–151` 已用生产游标断言，`W/full:135` 没有实际 offered、consume 或起点。不能从 Q06 收齐总数推出游标推进正确。
    - **修法**：保留两只独立 cursor；从现有 `p1/p2/q1/q2` 和 `total()` 读取并输出，比较 q2 指针与 `data.data()+3`，先核实同一数组内预期地址再计算偏移，错误时只打印地址比较和大小。不添加额外 `next/consume`，不改生产类。
    - **验证与预期**：跑 G02、G04、Q06。完整组 1024+476、总数 1500、剩余 0；部分组第一次提供 1024，只消费 3，总数及下一起点偏移均 3、下次仍提供 1024。把 offered 当 consumed 必须在本组失败。
  - **[R2-53](../flash-fix/09-fx06-r3.md#r2-53) · G02-R2 PASS**：`W:586–587`、`L:578–579` 完整组 1024+476，部分组 `consume(3)` 后总数 3、下次偏移 3 且提供 1024。FI01-R3A/B 仅改同文件 G13。
- [ ] `G03` 实现 `round_guard/view_access` → 初始开放、关闭后失效，Windows 重开后旧令牌仍失效，新快照有效。
- [ ] `G04` 写 `call_some/run_batch` → 真实接收 3 包，条件每轮限 1，记录条件看到的累计数为 0、1、2；首轮限 0 不消耗队列。
  - [ ] `G04-FA` <a id="g04-fa"></a>**P1-03 · 首轮限 0 时保留已就绪的队首** · 前置 [C05-FA](06-connected.md#c05-fa) · 两端 · 仅 `tests/algorithms.cpp::run_g04`。
    - **问题与证据**：首轮 `:273–285` 在三包读光后才传零条件，只看返回值。即便误取一个就绪包再返回 0，也可能通过。`W:633 / L:613` 只记录进程（[首轮坐标](../flash-final.md#first-review)）。
    - **修法**：保留原三包每轮限 1 的对照。再投 `tag`，核发送 3 字节及接收端可读；给 `m2[0]` 非空缓冲和非零 bytes、flags、错误来源哨兵，保存快照。仍传**非空的一槽**给 `run_batch<kind::recv_from>`。条件用外部记录逐次保存 ec 和 total，返回 0。返回后立即比对槽，再用独立缓冲原生非阻塞 `receive_from` 两次；不能改用空 span 或以 `available()` 代替反查。
    - **验证与预期**：按[共用验证](../flash-final.md#repair)核 `mmsg.G04`。原组 `(ok,3)`、轨迹恰 `[0,1,2]`；新组条件仅一次 `(ok,0)`，算法返回 `(ok,0)`，三字段不变，第一次原生读取 `tag`、3、来源正确，第二次 `would_block`。条件未调用、丢包或改写槽均失败。
  - **[FINAL-R2 · G04-FA 功能 PASS](../flash-final.md#r2-review)**：E `:308–367` 已预投非空标记包、传非空槽、核零条件和原生反查。W642 / L622 是固定摘要。
  - [ ] `G04-FA3` <a id="g04-fa3"></a>**P2-02 · 打印实际条件轨迹和队首** · 前置 [I07-FA3](05-iocp.md#i07-fa3) · 双端 · 仅 `tests/algorithms.cpp::run_g04`。
    - **问题与证据**：E `:291–302,339–341,357–372` 固定输出 `[0,1,2]` 和 `condition_calls=1`。若轨迹长度正确但值错，失败信息也只有长度；报文内容错只报 `mismatch` 或长度。
    - **修法**：从 `seen/seen_ec`、`zero_seen` 输出真实轨迹及调用次数，失败也要能看到错误元素；先核范围，不访问空记录。分别打印两次 `run_batch` 返回结果、三包实际内容、标记包就绪长度及槽快照比较结果。保存第一次原生读的 ec、长度、内容和来源后才做第二次读，分别输出。不得再次调用条件生成诊断。
    - **验证与预期**：按[FA3 共用验证](../flash-final.md#r3-repair)核 `mmsg.G04`，限 1 得 `(ok,3)`、轨迹 `[0,1,2]`、`a,b,c`；限 0 仅一次条件 `(ok,0)`、算法 `(ok,0)`、快照不变、原生 `tag/3` 后 `would_block`。下一张 [G05-FA3](#g05-fa3)。
  - **[FINAL-R3 · G04-FA3 功能 PASS](../flash-final.md#r3-review)**：W652–653 / L632–633，限 1 的真实轨迹、限 0 的快照与原生反查有效。只退标记包的二进制显示。
  - [ ] `G04-FA4` <a id="g04-fa4"></a>**P2-03 · 零条件后的原生首读完整显示** · 前置 [I07-FA4](05-iocp.md#i07-fa4) · 双端 · 仅 `tests/algorithms.cpp::run_g04`。
    - **问题与证据**：R3 `:405–407,415–427,446–451` 已按长度保存 `first_text`，但摘要及 `fail` 最后使用 `%s`。若实际收到 `t`、零字节、`g`，内容错会被拒绝，日志却只剩 `t`，可能连后面的来源一并截掉。
    - **修法**：复用本函数的 `byte_text`，对已限长的第一次读回内容逐字节拼接显示串，摘要和失败消息均使用它。比较仍针对原 `probe_buf` 和 `pn`；保留独立的第二次读、来源、轨迹与槽快照。限 1 的三个单字节已有安全显示，不改。
    - **验证与预期**：按[FA4 共用验证](../flash-final.md#r4-repair)核 `mmsg.G04`。两端两配置限 1 仍 `(ok,3)`、`[0,1,2]`、`a,b,c`；限 0 一次条件、`(ok,0)`、快照不变，首读 `tag/3` 和正确来源，再读 `would_block`。静态推演 `74 00 67` 应能辨认中间 `0x00` 与最后的 `g`，仍按原出口失败。这是最后一张诊断卡，完成[冻结前核对](../flash-final.md#r4-repair)再进入 [FA01](../flash-final.md#fa01)。
  - **[FINAL-R4 · G04-FA4 PASS](../flash-final.md#r4-review)**：F 双端 Debug、Release 均见 W652–653 / L632–633。限 1 `(ok,3)`、轨迹 `[0,1,2]`、内容 `a,b,c`；限 0 一次条件、`(ok,0)`、快照不变，原生首读 `t,a,g` 共 3 字节、来源正确，再读 `would_block`。`tests/algorithms.cpp:405–410,449–456` 只转义显示串。静态推演 `74 00 67` 显示 `t,0x00,g`，原始三字节不符返回 15。不重启 FA01。
- [ ] `G05` 导出两组同步发送 → `transfer_exactly(1)` 只发第一条，后续长度哨兵不变，非零 flags 的异常和 ec 一致。
  - [ ] `G05-FA` <a id="g05-fa"></a>**P1-04a · 真实 12 项同步发送只发第一条** · 前置 [G04-FA](#g04-fa) · 两端 · 仅 `tests/algorithms.cpp::run_g05`。
    - **问题与证据**：首轮 `:299–326` 数组只有 2 项，第二项默认长度 0 也识别不出清零。`W:640 / L:620`。G13 两版覆盖重载转发，不能替代[主计划 M3](../udp-mmsg-extension-plan.md) 的 12 项输入。
    - **修法**：构造 12 项 `send_desc` 和独立、可区分且活到返回的 payload。首项 `one` 指向 `recv1`，其余 11 项都指向不同端口的 `recv2`。每项设不同非零长度哨兵（如 `700+i`）并存值。将**完整数组**传一次 `asio::sendmmsg_to(v, msgs, asio::transfer_exactly(1), ec)`，不要自行截成 1。逐项比较后，两端分别设非阻塞，原生反查。保留后面的非法 flags 异常与 ec 两种重载。
    - **验证与预期**：按[共用验证](../flash-final.md#repair)核 `mmsg.G05`。输入 12，返回 `(ok,1)`，首项写回 3，尾部 11/11 未变；`recv1` 仅收一次 `one`、3、来源正确，再读 `would_block`，`recv2` 首读即 `would_block`。多发、漏发、错误目的地、改写任一尾项都失败。非法 flags 仍是 `(invalid_argument,0)` 和同一错误的异常。
  - **[FINAL-R2 · G05-FA 功能 PASS](../flash-final.md#r2-review)**：E `:400–481` 真实 12 项、两个对端、尾项及错误重载均有断言。保留 `payloads[0]` 为 `one` 和已修复的显式转换。
  - [ ] `G05-FA3` <a id="g05-fa3"></a>**P2-02 · 报出实收内容和尾项计数** · 前置 [G04-FA3](#g04-fa3) · 双端 · 仅 `tests/algorithms.cpp::run_g05`。
    - **问题与证据**：A 的 `E:/tmp/fr2-win-ev/debug-full.log:643` 首包错时只显示 `ok/3/端点`，没有实际 payload。E `:439–444` 仍漏内容，`:484–487` 的 `11/11` 和队列结论是常量（W650 / L630）。
    - **修法**：在原循环累计已比较尾项数、首错下标；打印数组大小、调用 ec/条数、首项回写长度。`recv1` 首读后保存实际长度、有效字节、ec 和来源，失败时连同期望内容输出，再分别记第二次读和 `recv2` 的 ec。记录非法 flags 的 ec/条数、是否抛出及捕获的错误码。保留两只目的 socket、原输入和原失败码，不改 G13。
    - **验证与预期**：按[FA3 共用验证](../flash-final.md#r3-repair)核 `mmsg.G05`，12 项限 1 返回 `(ok,1)`、首项 3、实查 11、首错 `-1`，`recv1` 实收 `one/3` 后 `would_block`，`recv2` 首读 `would_block`，两个错误重载同为 `invalid_argument`。静态核对若首包是 `abc`，失败会同时显示 `one` 与 `abc`，不重跑 A。下一张 [G11-FA3](#g11-fa3)。
  - **[FINAL-R3 · G05-FA3 PASS](../flash-final.md#r3-review)**：W661–664 / L641–644，12 项限 1、尾部实查 11、`one` 的三个实收字节、两端反查及非法 flags 均已核。FINAL-R4 不改本函数。
- [ ] `G06` 导出两组同步接收 → 12 包 `transfer_all()` 无越界；`transfer_at_least(2)` 允许超过 2，另测用户非阻塞只到 1 包时返回 `(would_block,1)`。
- [ ] `G07` 写 `call_async_some`、状态机构造和 `start/advance/operator()/finish` → 内部直接构造 op，用默认 executor 和普通 callback，分三轮收三包，外层仅调用一次。首轮 0 走 `finish_immediately`，不得同步调用。
- [ ] `G08` 实现 continuation、`associator` 和显式 immediate 的排队续轮 → 用 `bind_executor`、计数 allocator 及定制 immediate executor 检查两种 get；首轮尊重原 handler，续轮为 continuation；取消 slot 是过滤后的子 slot。用允许内联的 executor 配合每轮限 1，确认下一轮不在同一发起栈递归。
- [ ] `G09` 加 `initiate_batch` → 内部 `async_initiate` 使用只可移动的 handler，确认启动才调用条件，销毁临时 view 不悬垂。
- [ ] `G10` 导出 `async_sendmmsg_to` → 12 包用自定义每轮上限 2，发给不同动态端口，最终 12，检查每项长度和实际收到的数据。
- [ ] `G11` 导出 `async_recvmmsg_from` → 预排队 12 包只收 1，第二槽哨兵不变，原生再收应为第二包。
  - [ ] `G11-FA` <a id="g11-fa"></a>**P1-04b · 真实 12 槽异步接收只取第一条** · 前置 [G05-FA](#g05-fa) · 两端 · 仅 `tests/algorithms.cpp::run_g11`。
    - **问题与证据**：首轮 `:1137–1163` 投了 12 包却只给 2 槽，只查第二项长度及下一包。首包内容为 0，与零初始化缓冲无法区分。`W:701 / L:681`。
    - **修法**：预投 12 个不同的单字节报文 `A` 至 `L`。建立 12 个 `recv_desc` 和 12 块独立 4 字节存储；各槽设非零 bytes、flags、非发送方来源和不同于 payload 的缓冲初值，按值保存。一次调用 `asio::async_recvmmsg_from(v, msgs, asio::transfer_exactly(1), handler{&st})`，传完整数组。完成后核首项和全部尾槽，再原生非阻塞逐包读余下 11 包及一次空队列。不改 G13 或版本化目标。
    - **验证与预期**：按[共用验证](../flash-final.md#repair)核 `mmsg.G11`。输入 12，发起栈 0、最终一次 `(ok,1)`；首项 `A`、1、flags=0、来源正确，尾部 11/11 三字段及缓冲未变。原生依次收 `B` 至 `L`、每包 1 字节且来源相同，再读 `would_block`；错序、缺包或多消费均失败。下一张 [J02-FA](08-acceptance.md#j02-fa)。
  - **[FINAL-R2 · G11-FA 功能 PASS](../flash-final.md#r2-review)**：E `:1292–1366` 已传完整 12 槽，核首包、尾部三字段和存储，原生逐包反查 B 至 L。
  - [ ] `G11-FA3` <a id="g11-fa3"></a>**P2-02 · 分开记录检查的槽与实际读回的包** · 前置 [G05-FA3](#g05-fa3) · 双端 · 仅 `tests/algorithms.cpp::run_g11`。
    - **问题与证据**：E `:1328–1339` 首项失败漏内容，尾项不论哪个字段错都只报 bytes；`:1368–1370` 将两种结果写成固定的 `11/11`、`B..L`（W712 / L692）。
    - **修法**：从 `st` 和首槽打印发起后和最终次数、ec、条数、实际字节、长度、flags、来源。两个现有循环各自计数：前者核尾槽、记录首错下标并在失败时给出字段和快照差异，后者从每次原生接收缓冲追加实收字符，不能按循环下标重建。最后一次空队列读取另记 ec，不算尾包。保持一次 `async_recvmmsg_from`。
    - **验证与预期**：按[FA3 共用验证](../flash-final.md#r3-repair)核 `mmsg.G11`，实传 12 槽、`0→1`、`(ok,1)`、`A/1`、flags=0、来源正确；实查尾槽 11、首错 `-1`，实读余包 11、顺序 `BCDEFGHIJKL`，再读 `would_block`。本轮下一张是 [J04-FA3](08-acceptance.md#j04-fa3)，不要回到旧 J02-FA。
  - **[FINAL-R3 · G11-FA3 功能 PASS](../flash-final.md#r3-review)**：W726–727 / L706–707，成功路径尾槽实查 11，余包实读 11 且顺序正确。错误路径的计数和显示仍需修正。
  - [ ] `G11-FA4` <a id="g11-fa4"></a>**P2-02 / P2-03 · 不把跳过的尾槽算作已查，保留完整错字节** · 前置 [J03-FA4](08-acceptance.md#j03-fa4) · 双端 · 仅 `tests/algorithms.cpp::run_g11`。
    - **问题与证据**：R3 `:1504–1507` 在 `continue` 前加 `tail_checked`，若槽 1 错，槽 2–11 没比较也会计入。`:1524–1529,1552–1555` 把四字节原串拼在下标前再交给 `%s`，NUL 可能截掉后续字节及下标。这两点均为静态推演。
    - **修法 1**：采用首错即止。进入实际比较的槽才加一次计数，包含出错槽；保留 bytes、flags、来源、存储的原判断顺序，记录首错槽号、字段、期望与实值后在本次循环末 `break`。先输出实际计数再走原非零出口；不要跳过比较却继续加数，不改原生余包循环。
    - **修法 2**：存储不等时复用本函数 `byte_text`，分别逐字节显示 `saved_storage[i]` 和 `storage[i]` 的全部四字节，下标独立输出。比较仍用原数组，不按 `bytes_transferred` 读取快照。
    - **验证与预期**：按[FA4 共用验证](../flash-final.md#r4-repair)核 `mmsg.G11`。正常 `0→1`、`(ok,1)`、`A/1`、尾槽 `11/-1`、原生 `11/BCDEFGHIJKL` 后 `would_block`。静态推演仅槽 1 或槽 6 首错时，`tail_checked/tail_first_bad` 分别为 `1/1` 或 `6/6`，均非零退出；存储 `78 00 7a 77` 要看到 `x`、`0x00`、`z`、`w` 与下标。下一张 [C05-FA4](06-connected.md#c05-fa4)。
  - **[FINAL-R4 · G11-FA4 PASS](../flash-final.md#r4-review)**：F 双端 Debug、Release 均见 W726–727 / L706–707，`0→1`、`(ok,1)`、`A/1`、尾槽实查 `11/-1`，原生读回 `BCDEFGHIJKL` 后 `would_block`。`tests/algorithms.cpp:1507–1542,1565–1568` 计入首错槽后立即退出。静态推演：槽 1 或 6 首错分别为 `1/1`、`6/6`；存储差异按四字节显示期望、实值（如 `x,0x00,z,w`）及下标，返回 5。未注入故障。
- [ ] `G12` 导出 `async_sendmmsg` 和 `async_recvmmsg` → 双向已连接端到端，零字节夹在两个普通包之间，累计为 3，两个外层各完成一次。
- [ ] `G13` 两头补齐 `using` → 分别以 `asio::`、`asio::mmsg::` 和 ADL 调用；覆盖 `flags=0`、条件和回调三种尾参数的消歧；错误方向、裸 socket、临时 vector 不可调用。
- [ ] `G14` 建立 `impl/src.hpp`，按 [08 的编译边界](08-acceptance.md) → 在独立测试目标开启 `ASIO_SEPARATE_COMPILATION`，单 TU 引入一次实现入口能链接并执行一次组合收发；header-only 错引实现入口应编译失败。M4 再验多 TU。

## Q · 集成反例（G 后，默认只改 `tests/composed_loopback.cpp`）

不可用 sleep 猜测轮次。测试条件对象 `step_probe` 持共享记录，在 `operator()(const EC&,N total)` 记录进度并返回设定上限。要**在第二轮已发起之后**取消时，条件看到 total=1 后把发射动作 `post` 到同一串行 executor 并返回 1，让状态机先挂起；要**在第二轮发起之前**关 socket 时，在条件内同步 close 后返回 1。两者不可混用。

- [ ] `Q01` 零进度：空队列首轮挂起，单独发纯 `total`，之后送齐两包 → 成功 2；独立用例发 `partial` 和 `terminal` → `operation_aborted,0`。
- [ ] `Q02` 预投一包，第二轮挂起：纯 `total` 后投第二包 → 成功 2；`partial` 和 `terminal` → `operation_aborted,1`，第一项保留、尾项不变。
- [ ] `Q03` 第二轮前 close → `operation_aborted,1`；Windows 还要 close+reopen、投新包，旧算法不得读取新包，另起原生接收验证。
- [ ] `Q04` 两个独立 signal，同一 socket 一读一写。写用每轮限 1 的多轮操作，读挂起时取消读 → 写须到达对端并完成。反方向在写条件中触发轮间 partial，已挂起的读仍正常完成；注明这是组合间隙，不代证内核发送阻塞。
- [ ] `Q05` 对组合入口复跑临时 view + deferred、`use_awaitable`、`as_tuple`、`redirect_error`、`cancel_after`、`||/&&` 和关联 strand → 核实每轮传播且最终只恢复一次。沿用 [T](06-connected.md) 夹具，至少有一次真实部分进度。
- [ ] `Q06` 1500 包真实 UDP：先挂 1500 槽组合接收，发送端每次投 16 包，接收端条件观察到累计数达到窗口末尾才 post 下一批，最后一批按余量发送。另测一次 1500 项组合发送，接收端并行排空，发送条件每轮限 16 → 核对每轮累计数、包序和最终 payload，实际轮数至少 2；**准确**的 1024+476 只由 G02 的生产 cursor 证明。丢包、超时单列，不能降到 12 包后记通过。
- [ ] `Q07` 第二轮挂起后销毁上下文 → 第一轮提交结果仍在，尾槽不提交，无最终回调，释放配平。
- [ ] `Q08` 在同一串行执行器中发起并显式绑定可内联的 immediate executor，每轮限 1，连续 2048 条小包发送 → 用带深度计数的执行器验证内联深度不随批次增加，外层一次完成，接收端并行排空。完整回归并独立复核后停止，等待 M4。
