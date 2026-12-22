# 06 · M2 已连接原语、分段、协程与关联特征

前置 [J](08-acceptance.md) 完成并获 M2 授权。[符号和运行命令](README.md)。本阶段不加新的 Service、协程对象、调度器或组合循环；只补齐两个 K 的实例和验证已有机制。先 C 再 T。

## C · 连接模式的差异清单

参考 `basic_datagram_socket.hpp::async_send/async_receive`、`detail/reactive_socket_service_base.hpp`、`detail/win_iocp_socket_service_base.hpp`、`detail/win_iocp_socket_recv_op.hpp`。只在以下位置填充缺少的 `if constexpr` 分支；已有模板能满足就只加测试。

- `detail/message_traits.hpp`：`kind::send` 对 `send_message<B>`，`kind::recv` 对 `recv_message<B>`。没有 source/destination，不能用虚构的 endpoint 占位。`detail/batch_result.hpp` 中接收仍提交 flags；发送只提交 bytes。
- `detail/mmsg_ops.hpp` 和 `detail/impl/mmsg_ops.ipp`：[02](02-batch.md) 的 `fill_header` 不传地址；Windows `win_send(...,nullptr,...)`、`win_recv(...,nullptr,...)` 分派到 `WSASend/WSARecv`。禁止用循环 `socket.send/receive` 代替 Linux mmsg。调用方已经 `connect`，库不替它连接，不查询远端来模拟 `send_to`。
- [R](04-reactive.md) 的 `do_perform`、`op_type` 不变。[I](05-iocp.md) 的 `submit_slot0` 调 `start_send_op/start_receive_op`，`noop=false`；`resolve` 接收调用 `complete_iocp_recv`，按 UDP 语义保留零字节报文。原有未连接路径不得改成连接路径。
- `mmsg_socket_view.hpp` 和 `impl/mmsg_socket_view.ipp`：照 [V 的六重载](01-object.md) 新增 `sendmmsg_some/async_sendmmsg_some`、`recvmmsg_some/async_recvmmsg_some`，只映射到 `sync_impl<send/recv>`、`async_impl<send/recv>`。公共返回值是条数，不能以某包 bytes 为 0 停止。

`tests/connected.cpp` 用两个动态端口，先 bind 双方再互相 `connect`。仅在验证单侧时用原生对端；端到端用双方 view。0 长度发送用小超时和接收端观测，不能只检查本地 `bytes_transferred==0`。

- [ ] `C01` 实例化 `some<send>` 和公开四个同步发送重载 → 两包内容及顺序正确；传 `send_to_message` 编译期拒绝。
- [ ] `C02` 实例化 `some<recv>` 和四个同步接收重载 → 1 包/32 槽、预置脏 flags、超长报文截断；普通包清旧 flags。
- [ ] `C03` 接 `async_sendmmsg_some` 两个重载及当前后端的发送分支 → 单次完成返回条数，普通与非零 flags 错误均覆盖。Windows 另调用内部 `submit_slot0<send>` 验证真实重叠提交。
- [ ] `C04` 接 `async_recvmmsg_some` 两个重载及当前后端的接收分支 → 已排队和先挂起后到达两路径，短槽都得到截断而非错误。
- [ ] `C05` 连接/非连接各发送空负载再发送非空包 → 同步和异步分别验证收到了两条、第一项 bytes 为 0、第二项非空；空槽数组对照应完全不消耗队列。
  - [ ] `C05-FA` <a id="c05-fa"></a>**P1-02 · 区分零字节报文和零个接收槽** · 派发在 [I07-FA](05-iocp.md#i07-fa) 后 · 两端 · 仅 `tests/connected.cpp::run_c05`。
    - **问题与证据**：首轮 `:402–478` 只有连接同步、非连接异步。`:429–439` 先读光两包再传空 span，队列本来就空，不能证明没有丢弃队首。`W:420 / L:400` 只记录进程，不能补足缺少的组合。
    - **修法 1**：保留已有两组，补连接异步和非连接同步，四组各用独立回环 socket。连接组用 `sendmmsg_some/recvmmsg_some`，非连接组用 `sendmmsg_to_some/recvmmsg_from_some`，异步用对应 `async_` 入口。每组先发送两项 `[长度 0, "data"]`，核发送完成后再启动两槽接收；两槽均有非零可写容量。预填非零结果哨兵，核每项实际写回、第二项内容，非连接组另核两项来源；不要用 `available()` 判断零长包是否存在。
    - **修法 2**：每组另原生投递一个可识别的非空标记包，例如 `tag`，核发送长度与接收端可读。传该方向**零个描述符**的空 span 给同模式接收；完成后用独立缓冲做原生非阻塞 `receive` 或 `receive_from`，第一次应取回 `tag`，第二次才应 `would_block`。异步收发和空批各用独立计数，按次驱动；保留 C06 的零容量单槽对照。
    - **验证与预期**：按[共用验证](../flash-final.md#repair)核 `mmsg.C05`，四组逐一记录发送与接收 `(ok,2)`、两端长度 `[0,4]`、接收 flags `[0,0]`、内容和适用来源正确；空批 `(ok,0)`、原生反查 `(ok,3,"tag")` 后 `would_block`。任何一组把零长包当空批、少收一条或吞掉标记包都必须失败。
  - **[FINAL-R2 · C05-FA BLOCK](../flash-final.md#r2-review)**：四种组合、零长包接收、空批保留 `tag` 和原生反查已成立；仅退发送结果回写和诊断。
  - [ ] `C05-FA3` <a id="c05-fa3"></a>**P1-01 / P2-02 · 四组发送结果必须分别写回** · 前置 [FA10-B](../flash-final.md#fa10-b) · 双端 · 仅 `tests/connected.cpp::run_c05`。
    - **问题与证据**：E `:427–435,499–510,588–597,673–686` 只查发送 ec、条数和适用回调次数。`tx` 默认长度为 0，零长包未写回也看不出。`:759–766` 的固定摘要（W428 / L408）不能证明发送长度来自 `tx`。两包送达但漏掉 `batch_result::commit` 中的发送回写仍可通过。
    - **修法**：保留连接同步、连接异步、非连接同步、非连接异步四组。每组设置好 buffers 和适用 destination 后、发起前，设 `tx[0].bytes_transferred = 701;`、`tx[1].bytes_transferred = 702;`。同步返回成功或异步 `run()` 完成且确认一次 `(ok,2)` 后，**启动接收之前**逐项断言实际 `tx` 长度分别为 0 和 4，勿用 buffer 长度、接收结果或成功条数代替。失败沿用 `fail` 打印组、槽号、期望和实际长度，返回非零。
    - **诊断**：删除固定汇总，每组在作用域内分别记录实际发送和接收 ec、条数、`tx`/`rx` 长度、接收 flags、第二项内容、适用来源、空批及两次原生读取结果。异步各报发起后与完成时的次数；复用 ec 或 probe 缓冲前先记录。原生 `tag` 发送失败给真实长度，不只写 `short`。
    - **验证与预期**：按[FA3 共用验证](../flash-final.md#r3-repair)核 `mmsg.C05`。四组各见发送和接收均 `(ok,2)`、`tx=[0,4]`、`rx=[0,4]`、flags `[0,0]`、`data`，非连接两项来源正确；空批 `(ok,0)` 后 `tag/3` 再 `would_block`，各异步调用次数 `0→1`。静态核对任一项留在 701 或 702 都会失败。下一张 [J02-FA3](08-acceptance.md#j02-fa3)。
  - **[FINAL-R3 · C05-FA3 功能 PASS](../flash-final.md#r3-review)**：W435–438 / L415–418，四组 `701/702` 均在接收前验证写回 `0/4`。保留八个发送长度断言和所有接收对照，仅退字节显示。
  - [ ] `C05-FA4` <a id="c05-fa4"></a>**P2-03 · 四组第二包及标记包都按长度显示** · 前置 [G11-FA4](07-algorithms.md#g11-fa4) · 双端 · 仅 `tests/connected.cpp::run_c05`。
    - **问题与证据**：R3 `:404–409,460–473,497–520,585–655,721–789,866–946` 保存了有界的 `payload` 和 `first_text`，但最终用 `%s` 输出原串。若第二包或原生 `tag` 中间出现 NUL，失败消息无法显示完整内容及可能跟在后面的端点。
    - **修法**：在 `run_c05` 内放一个四组共用的有界字节显示 lambda。每组分别对接收第二槽和原生第一次读取的已限长数据生成显示串，替换摘要及相应 `fail` 的原串参数。保留原始长度、`std::string_view` 字节比较、来源、错误码与独立回调次数。首包长度 0 不读缓冲，不得为打印再收一次。
    - **验证与预期**：按[FA4 共用验证](../flash-final.md#r4-repair)核 `mmsg.C05`。四组收发均 `(ok,2)`、两端长度 `[0,4]`、接收 flags `[0,0]`、`data`；空批 `(ok,0)` 后 `tag/3` 再 `would_block`，非连接来源正确。静态推演 `64 00 74 61`、`74 00 67` 应分别保留 `0x00` 后的 `ta`、`g`，错内容仍非零退出。下一张 [I07-FA4](05-iocp.md#i07-fa4)。
  - **[FINAL-R4 · C05-FA4 PASS](../flash-final.md#r4-review)**：F 双端 Debug、Release 均见 W435–438 / L415–418。四组收发 `(ok,2)`、`tx=rx=[0,4]`、flags `[0,0]`、`payload=d,a,t,a`；空批 `(ok,0)` 后首读 `t,a,g` 共 3 字节，再读 `would_block`，非连接来源正确。`tests/connected.cpp:415–431` 只改变显示。静态推演：`d,0x00,t,a`、`t,0x00,g` 保留 NUL 后字节；原始内容断言按四组顺序分别返回 5/17/36/58、9/22/40/63。
- [ ] `C06` 验证空 buffer sequence、单个长度 0 buffer、多个空段 → 实际传一条零字节报文。非空包进零容量槽应成功计一条、长度 0、有截断标志。禁止将“零容量接收”优化成等待可读。
- [ ] `C07` `32×3` 段 → 每段写不同包序、段号和尾字节，预排队后真实收发 32 条；核对全部 96 段内容、每包全长、未截断。对照 `32×2` 与 `33×1`。
- [ ] `C08` 用 D 的同一构建入口观察 `layout/buffers/headers/results.slots` 的 `uses_heap`（headers 仅 POSIX）→ 32×2 均内联、32×3 仅分段溢出、33×1 报文及结果溢出；配合下一条区分数组和 op 的分配。
- [ ] `C09` 预热后用 `bind_allocator` 绑定预分配存储的计数 allocator 跑 32 个单段包 → 记录实际 op 分配次数、大小和释放；使用独立测试进程的分配计数覆盖普通及对齐 `new/new[]`，限定测量窗口、不含建 socket/填包/输出，校准一次已知溢出作正对照。只在控制住 executor 与存储来源时断言稳态零额外分配；看不到的分配不能写 PASS。

## T · 异步链可观察的语义

`tests/tokens.cpp`。参考 `use_awaitable.hpp`、`deferred.hpp`、`as_tuple.hpp`、`redirect_error.hpp`、`cancel_after.hpp`、`experimental/awaitable_operators.hpp`、`bind_immediate_executor.hpp`。T 默认只改测试；失败时根据归因重新打开 V（转换）、U（发起）、A（完成）或当前后端卡，不给某种 token 加硬编码分支。

测试夹具 `run_case(io,awaitable<void>)` 用 `co_spawn` 和捕获 `exception_ptr` 的最终 handler，记录结束次数，`run()` 后断言完成一次并重新抛出异常。协程用具名函数，所引用的 socket、payload、描述符和信号在整个用例期间存活。不使用吞异常的 `detached` 证明成功。每项至少选一个真实读写入口，连接与非连接都要出现。

- [ ] `T01` 默认 token：保存临时 `udp_mmsg_view(s).async_recvmmsg_from_some(array)` 的返回值，销毁 view → 投非空包后原生 `available` 可见数据，未提前消费；启动惰性对象后原 array 得到结果。
- [ ] `T02` 显式 `deferred` → 存活的左值 vector 与临时 `span` 启动成功，未启动就销毁的操作不发包、不写结果；临时 vector 以编译期负例拒绝，不实际制造悬垂。
- [ ] `T03` `use_awaitable` → `co_await` 成功返回 `N`，非法 flags 抛 `system_error` 且 code 精确；一次完整读写链只恢复一次对应 await。
- [ ] `T04` `use_awaitable_t<>::as_default_on` **先移动 socket 再创建 view** → 推导保留适配 executor，无 token 收发能直接 `co_await`。不移动已被借用的 socket。
- [ ] `T05` 分别对 view 使用 `use_awaitable_t<>`、`as_tuple_t<use_awaitable_t<>>`、`deferred_t` 的 `as_default_on` → 原 socket 不移交，三种默认 token 的结果形态和真实写回正确。
  - <a id="t05-fx06"></a>**2026-12-18 · FX06 追补（待修，仅 `tests/tokens.cpp::run_t05`）**：`:460–523` 丢弃 awaitable 返回条数、tuple 接收结果及 deferred 两侧回调参数。单看接收长度，错误的完成结果也能过。
    - **补修**：三组各自保留发送/接收结果和完成次数，用不同的非空 payload；前两组检查 `run_case` 返回值、最终完成次数及每次 await 的条数，tuple 另查两次 ec，失败抛出或显式传到外层。deferred 两侧各放一个记录回调，启动前不得完成。继续适配 view，不改成 T04 的 socket 适配。
    - **验证与预期**：跑 T04、T05、T06。三组原 socket 均保持打开，发送和接收各成功 1 条、写回长度与 payload 一致、来源正确。记录缺失、非空 ec、错条数或重复回调均非零退出，即使存储内容正确也不能通过。
  - [ ] `T05-R2` <a id="t05-r2"></a>**只补默认 token 诊断和取证** · 前置：[S53](../flash-fix/08-fx06-r2.md#s53) · 双端 · 仅 `tests/tokens.cpp` 的 T05。
    - **问题与证据**：`:450–665` 三组正例主体已具备；`:499–510` 坏样本失败只返回数字。`fb01/Testing/Temporary/LastTest.log:900–902` 是另一构建，`W/full:119`、`L/full:119` 无实值。
    - **修法**：保留 view 适配及三个 payload。让每个自检失败说明样本名、输入、期望与判定；确保真实结果不符及捕获异常时都能看到收发计数、完成次数、内容、来源、原 socket 是否打开。deferred 记录驱动前两侧 calls，不以写死的成功值代替计数。
    - **验证与预期**：跑 T04–T06，保存新构建的 `-V`。awaitable/tuple 均完成 1 次、收发各 1 条，tuple 两次 ec 为空；deferred 驱动前 `0/0`，结束 `1/1`，两侧 `(ok,1)`。三个内容分别 `1/2/3`，缺完成、错条数样本均拒绝。不重写 token 链。
  - **[R2-53](../flash-fix/09-fx06-r3.md#r2-53) · T05-R2 PASS**：`W:495–497`、`L:487–489` 三组内容 `1/2/3`，awaitable 和 tuple 完成一次、各收发 1 条；deferred 驱动前 `0/0`，结束 `1/1`。保留原 view 适配。
- [ ] `T06` `as_tuple(use_awaitable)` 与 `redirect_error(use_awaitable,ec)` → 成功和非法 flags 分别检查 `(ec,n)`、返回 n 及外部 ec，错误不变成异常。
  - <a id="t06-fx06"></a>**2026-12-18 · FX06 追补（待修，仅 `tests/tokens.cpp::run_t06`）**：`:543–587` 丢弃 `n3`，且两组忽略 `run_case` 返回值；初始 `ok=true` 不是恢复证据。
    - **补修**：分别记录 tuple 和 redirect_error 的成功、非法 flags 结果。显式检查 `n3==0`，错误码按完整 `error_code` 比较。每组必须 `run_case` 成功、最终完成 1 次且走到最后一个断言；异常由夹具上抛，不以 `co_return` 吞错。
    - **验证与预期**：跑 T03、T05、T06。两种适配的成功均为 `({},1)`，非法 flags 均为 `(invalid_argument,0)`；用同一判定函数验证 `(invalid_argument,1)`、完成 0 次均被拒绝。
  - [ ] `T06-R2` <a id="t06-r2"></a>**两种适配共用结果判定和诊断** · 前置：S53 · 双端 · 仅 `tests/tokens.cpp` 的 T06。
    - **问题与证据**：`:725–751,792–794,829–831` tuple 另写一套判断，自检和 redirect 才用 `t06_pair_ok`。旧 `fb01` 日志 `:918–919` 不属于冻结构建，双端 `full:121` 没有两对实值。
    - **修法**：tuple 用真实 `ec1/n1,ec3/n3,completions,reached_end` 调现有 `t06_pair_ok`，另外保留 `run_case` 和接收 `ec2/n2`；redirect 仍用同一函数。保留完整 error_code 比较、异常传递；包括自检在内，失败输出输入与期望，不能只 return 90–95。
    - **验证与预期**：跑 T03、T05、T06。自检错误条数、0 完成、未到末端均拒绝；两个实际子例均 `ok=1 completions=1 reached_end=1`，成功 1 条，非法 flags 为 `(invalid_argument,0)`；日志写真实类别和值，不能硬编码 Windows 的 10022。
  - **[R2-53](../flash-fix/09-fx06-r3.md#r2-53) · T06-R2 PASS**：`W:511–512`、`L:503–504` 两种适配均到达末端并完成一次，成功 1 条，非法 flags 为 `asio.system:10022/22`、0 条。保留完整 ec 和共享判定。
- [ ] `T07` `cancel_after` 限时空读 → `operation_aborted,0`，随后同向读可成功。计时、操作及取消必须串行；外层 watchdog 比取消定时器长，超时不能算取消通过。
- [ ] `T08` `awaitable_operators::operator||`：空读与定时器竞速 → 定时器赢、读操作被取消且没有遗留消费；另投包让读赢。不要只验证 variant 可编译。
  - <a id="t08-fx06"></a>**2026-12-18 · FX06 追补（待修，仅 `tests/tokens.cpp::run_t08`）**：`:649–674` 第二组只是普通读，没有第二个 `||`，无法验证读获胜时的返回分支和定时器取消。
    - **补修**：两组均用 `read(as_tuple(use_awaitable)) || timer.async_wait(use_awaitable)`，每组独立且存活到竞速结束的 timer。先在空队列等定时器胜出，检查接收元数据非零哨兵未变；第一组结束后在同一 socket 预投唯一的 `wi`，确认可读，再与较长但有限的 timer 竞速。保留同向重用语义，不留下两个在途读。
    - **验证与预期**：跑 T07、T08、Q05。两次 `run_case` 各完成一次，variant 索引依次为 1、0；第二次解包读结果 `({},1)`、长度 2、内容和来源正确，随后原生非阻塞读为 `would_block`。不以耗时猜胜者，定时器两次都赢或外层超时均失败。
  - [ ] `T08-R2` <a id="t08-r2"></a>**P1 · 同一 receiver 两轮竞速，直接观测定时器取消** · 前置：S53 · 双端 · 仅 `tests/tokens.cpp::run_t08` 及具名测试协程。
    - **问题与证据**：`:889–940` 重建了 socket，不能证明同向重用；`run_case:49–64` 已经跑完 io，`:1003–1014` 再 run 得 0 也可能是定时器自然到期。旧 `fb01` 日志 `:950–951` 只有胜者，不是取消证据。
    - **修法**：外层只建一只 io 和 receiver，缓存完整本地 endpoint，两轮绝不 close/open 或换对象。每轮独立 timer、rx、记录。加具名 `awaitable<void> observed_wait(steady_timer&, wait_record&)`：进入时计数，内部只 `co_await timer.async_wait(asio::use_awaitable)` 一次，正常记录成功；捕获 `asio::system_error` 保存 `code()` 和结束次数后**原样抛出**。两轮都用 `read(as_tuple(use_awaitable)) || observed_wait(...)`，不可吞取消变成成功、另挂一次 wait 或测试主动 cancel。记录对象活过 `run_case`。
    - **验证与预期**：跑 T07、T08、Q05。第一轮空读，timer 成功一次，variant=1，`(777,5,4444)` 不变。第一轮结束后向原 endpoint 预投唯一 `wi`，确认可读，第二轮读胜 variant=0，读 `(ok,1)`、2 字节、flags=0、来源正确；timer 进入和结束各一次、错误精确为 `operation_aborted`。两轮外层各一次；最后原生读 `would_block`，排空无遗留仅为辅证。用“读赢但 timer 成功/未结束”的记录验同一判定器必须拒绝；若未能直接观测失败方，报 BLOCK，禁止改用耗时。
  - **[R2-53](../flash-fix/09-fx06-r3.md#r2-53) · T08-R2 PASS**：`W:527–528`、`L:519–520` 同一 receiver 两轮 variant `1→0`，先保留哨兵再读到 `wi`；失败方 timer 实测 `operation_aborted`（995/125）。不改竞速链。
- [ ] `T09` `operator&&`：同一 socket 一个读加一个写，由对端回送 → 核对两个返回条数及数据；不发起两个同向操作。
  - <a id="t09-fx06"></a>**2026-12-18 · FX06 追补（待修，仅 `tests/tokens.cpp::run_t09`）**：`:703–711` 将阻塞 `receive_from` 投给唯一 worker，依赖发送在该任务之前已经发生；发送延后时同一 worker 无法推进。
    - **补修**：参照 [FH03](../flash-fix/01-harness.md#fh03) 的异步对端，外层持有 peer 缓冲、endpoint、错误和计数。在进入协程前先挂 `b.async_receive_from`，收到正确的 `ec` 两字节及来源后再 `async_send_to` 原路回送。两个原生回调均检查错误、字节和次数；对端失败时记录错误并结束挂读，不能只置 `peer_done`。A 侧仍用原语的 `&&`，不换组合算法。
    - **验证与预期**：跑 T08、T09、Q05。单线程无阻塞等待；对端收发各 1 次、各 2 字节；`&&` 返回条数 `(1,1)`，回送内容和来源正确，`run_case` 恰完成一次。任一对端错误必须使进程失败。
  - [ ] `T09-R2` <a id="t09-r2"></a>**保留异步回送，补超时清理和新日志** · 前置：S53 · 双端 · 仅 `tests/tokens.cpp::run_t09`。
    - **问题与证据**：`:1071–1099,1141–1159` 预挂与收发断言已在；`:1101–1106` 超时只取消 A，若 B 仍等首包，可能等到进程超时。旧 `fb01` 的 `:967` 不能替代本轮 `full:127` 缺少的实值。这是静态风险，未报告真实挂死。
    - **修法**：仅 watchdog 真超时时置失败、用各自的 ec 版 `cancel` 收束 A/B，保留最初失败原因和后续取消结果；正常撤销 watchdog 不触发此分支。异常出口也打印两端实值。保留先挂 B 读、验对端后回送、A 用 `&&` 的单线程顺序。
    - **验证与预期**：跑 T08、T09、Q05。保存两端 T09 `-V`，`watchdog_fired=0 peer_error=0`，peer 收发均一次 `(ok,2)`，A 返回 `(1,1)`，正文 `ec`、来源正确、协程完成一次。超时标记即使其余字段正确也必须失败，不用真实超时作成功样本。
  - [ ] `T09-R3` <a id="t09-r3"></a>**P2 · 取消一次并区分未执行的清理** · 前置：[R2-53](../flash-fix/09-fx06-r3.md#r2-53) · 双端 · 仅 `tests/tokens.cpp::run_t09` 及本地清理记录。
    - **问题与证据**：`:1286–1303,1364–1392` 正常路径没有取消 socket，却打印初始化的 `invalid_argument`；`W:536`、`L:528` 显示 `watchdog_fired=0 first_failure=none` 同时 A/B 为 10022 或 22。`cleanup_abort` 对 B 连续 cancel 两次，取消回调还可能再次进入清理。
    - **修法**：给 A、B 各记是否尝试、次数、实际 ec；首次进入 `cleanup_abort` 先记根因并置清理标记，再各调用一次 ec 版 `cancel`，后续进入不得重置根因、覆盖结果或重复操作。删除第二次 B 取消及对应哨兵。正常、异常共用格式化：未调用写 `NOT-RUN`，调用过才输出 ec。正常仍只撤 watchdog；保留异步对端先挂读、验包后回送和 A 侧 `&&`。
    - **验证与预期**：用独立局部计数动作走同一清理入口两次，验证仅执行一次、A/B 各 1、首因不变；不得让正式超时算通过。双端跑 T08、T09、Q05。T09 正常 `cancel=(a=NOT-RUN b=NOT-RUN)`、次数 `0/0`、`watchdog_fired=peer_error=0`、peer 收发各一次 `(ok,2)`、A `(1,1)` 且协程结束一次。错误和超时仍非零退出，保留实际取消结果。
  - **[R3b](../flash-fix/10-fx06-r4.md#r3b) · T09-R3 PASS**：`tests/tokens.cpp:1280–1325,1372–1384,1445–1505`，`W:557–558`、`L:537–538`。同一清理入口两次只取消各 1 次，首因保留；正式路径 A/B 取消均 `NOT-RUN`、次数 `0/0`，对端收发各一次 2 字节，`r_n=w_n=1`。保留异步回送和清理顺序，只回归。
- [ ] `T10` 检查空批、错误和预排队 → 默认 immediate 非重入；`bind_immediate_executor` 用单独可辨认的 executor，确认被派发到该 executor。挂起后完成用普通关联 executor 对照，不能把所有完成都塞入 immediate executor。
- [ ] `T11` `bind_executor(strand,...)` 结合 move-only handler、`bind_allocator` → 记录实际执行 strand、释放早于回调、正常/取消/销毁均无滞留。完成 M2 回归与独立复核，停止等待 M3。
