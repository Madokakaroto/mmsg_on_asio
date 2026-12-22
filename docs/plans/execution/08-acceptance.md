# 08 · 测试夹具、M1 联合验收与 M4 交付

[执行规则与命令](README.md) · [主计划 §5–7](../udp-mmsg-extension-plan.md)。J 是 **M1** 的最后一组，不要等到 M4 才跑。M2 的验收在 [C/T](06-connected.md)，M3 在 [G/Q](07-algorithms.md)。这里只设计测试，未运行的卡一律不是 PASS。

## 所有阶段的测试约定

按需在 `tests/support.hpp` 中提取下列夹具，单卡先用本地函数，第二处复用再提取。不要添加测试框架依赖，不把测试 hook 放进生产头。`tests/CMakeLists.txt` 只负责目标、用例选择、平台条件与超时。每个子用例须能以进程非零退出报告失败，Release 下也生效。

- `check(bool ok,const char* what)`：失败记录用例 ID、预期和实值、错误 category/value；致命前置失败不继续访问空对象。不能只用会随 `NDEBUG` 消失的 assert。
- `udp_pair`：`io_context io` 先于两个 socket 构造且最后析构，绑定 `address_v4::loopback(),0`，`connect_both()` 用真实 `local_endpoint()` 互连。预排队用原生同步发、非消费就绪检查；禁止固定端口、外网或无限重试。不得用 Windows `async_wait` 引入待测之外的 reactor。
- `fixture<N,Size>`：各槽独立 payload、描述符和期望值，`seed(i)` 填序号及不同尾字节，`poison()` 预置非零 bytes/flags 和不同来源，`check_prefix(k)` 校验前 k 的全部元数据和 payload 前缀，`check_tail(k)` 对照原始哨兵。保存用户结果的对象须活过被测 op 和 context 销毁。
- `recording_handler` 和 `counting_allocator<T>`：外部共享计数状态，`operator()(EC,N)` 记调用次数、错误、条数、执行器、回调时活跃 op；`allocate/deallocate` 支持 rebind，检查释放平衡及 handler 捕获的最后一个对象是否释放。正常、取消和 abandon 各有对照。不要将 allocator 能看到的范围扩大解释。
- `run_until_done`：有限期 timer 到期记录失败并取消未完成操作；成功时撤销 timer，排空余下工作，再核对回调次数。同步阻塞测试另靠 CTest 进程超时。`run()` 返回后再次使用先 `restart()`；需要区分“已提交”“已完成”“已派发”时用串行 executor、条件对象或原生完成证据，禁止靠 sleep。
- 销毁测试：外层先建结果、signal、资源计数，内层依次建 context 和 socket，发起后不再 `run/poll`，正常逆序析构；在内层之外断言。无需已销毁 socket 仍存活，不调用已失效 view。`stop()` 后 `restart/run` 能恢复是单独正对照。

## J · M1 两端接入（前置当前平台 U）

`tests/udp_loopback.cpp` 只从 `<mmsg/mmsg.hpp>` 接入扩展，真实 `udp::socket` 作对端或双方都用 view。除专门的 Windows 观察器外不借 detail 构造成功结果。每个用例在无定制 immediate executor 下先检查回调次数为 0，完成后再检查次数为 1，销毁用例除外。

- [ ] `J01` 最小闭环：空读先挂 `async_recvmmsg_from_some`，再用 `async_sendmmsg_to_some` 发非空包 → 收发均 `({},1)`，payload、两边长度、来源精确。
- [ ] `J02` 同步/异步各在 32 个非空槽中预投 1 包 → 不给第 2 包也必须限时 `!ec && count==1`；随后预投 16 包应一轮完成 16，尾槽不变。不能用 16 个回调凑总数。
  - [ ] `J02-FA` <a id="j02-fa"></a>**P2-01a · 部分接收保护整个尾部** · 前置 [G11-FA](07-algorithms.md#g11-fa) · 两端 · 仅 `tests/udp_loopback.cpp::run_j02`。
    - **问题与证据**：首轮 `:394–466` 的两组 32 槽只检查第二槽的部分字段，16 包组只验尾槽 bytes。若清空更后槽的来源或 flags，仍可能通过。`W:310 / L:310` 只证明运行了 J02（[首轮坐标](../flash-final.md#first-review)）。
    - **修法**：保留同步 1/32、异步 1/32、异步 16/17 三组。每槽独立缓冲，用不同非零 bytes、flags 和非发送者的有效 endpoint 作哨兵，调用前按值保存三字段。逐项验证成功前缀的两字节内容、长度 2、flags=0、真实来源；从实际完成数到末尾逐槽比对完整快照。先核条数，再索引；每组只调用一次对应的同步或异步原语。
    - **验证与预期**：按[共用验证](../flash-final.md#repair)核 `mmsg.J02`。三组 `(ok,1)/(ok,1)/(ok,16)`，尾槽实际检查数依次 31/31/1，首错下标均无；错一个字段即报组名、下标、期望与实值，非零退出。
  - **[FINAL-R2 · J02-FA 局部退修](../flash-final.md#r2-review)**：三组成功前缀和全部尾槽已检查；仅补字段区分性和实值。
  - [ ] `J02-FA3` <a id="j02-fa3"></a>**P2-01 / P2-02 · 单独复制任一尾槽字段也要能发现** · 前置 [C05-FA3](06-connected.md#c05-fa3) · 双端 · 仅 `tests/udp_loopback.cpp::run_j02`。
    - **问题与证据**：E `:424–430,469–475,520–525` 同组 flags 和 source 相同；若只将槽 1 的来源或 flags 写入槽 2，旧比较仍通过。`:555–558` 的 `tail_checked=31/31/1` 是固定文本（W313 / L313）。
    - **修法**：三组均按槽 `i` 设置不同的非零 bytes、flags、完整来源，例如 `900+i`、`static_cast<int>(100+i)`、回环地址加 `static_cast<unsigned short>(1000+i)` 作元数据哨兵（不绑定这些端口，确认不等于发送端）。逐槽按值存三字段快照。先查 ec、条数和适用回调次数，再核前缀内容和元数据，从实际 `n` 到末尾逐字段与**本槽**快照比；不能与同一个 `sentinel_ep` 或另一个槽比较。
    - **诊断**：每组用局部计数分别累计真实检查的前缀和尾槽，输出实测 ec、条数、异步发起后及最终次数、两种检查数、首错下标。失败报组、下标、实际出错字段、对应快照和实值，内容错也给出两字节实值，返回非零。删除固定汇总。
    - **验证与预期**：按[FA3 共用验证](../flash-final.md#r3-repair)核 `mmsg.J02`。同步 1/32、异步 1/32、异步 16/17 分别为 `(ok,1)/(ok,1)/(ok,16)`，异步均 `0→1` 次。前缀各包长度 2、flags=0、来源为 `sender_ep`，内容分别是 `s1`、`a1`、`aA` 至 `pP`。前缀检查 `1/1/16`、尾部 `31/31/1`、首错均 `-1`。静态核对跨槽只复制 flags 或只复制来源都能定位到目标槽。下一张 [J03-FA3](#j03-fa3)。
  - **[FINAL-R3 · J02-FA3 PASS](../flash-final.md#r3-review)**：W313–315 / L313–315，三组尾槽实查 31、31、1，首错均 `-1`。`run_j02` 已按槽保存不同的 bytes、flags 和端点并逐项拒绝不符。FINAL-R4 仅随全量回归，不改本函数。
- [ ] `J03` 发送 9 字节到 4 字节接收槽，预排队和先挂起后发两条路径 → `({},1)`、前四字节、bytes=4、flags 精确为 `message_truncated`、来源正确。复用槽收普通包清旧 flags。
  - [ ] `J03-FA` <a id="j03-fa"></a>**P1-01a · 截断前缀、来源及原槽复用** · 前置 [FA10-A](../flash-final.md#fa10-a) · 两端 · 仅 `tests/udp_loopback.cpp::run_j03`。
    - **问题与证据**：首轮 `:482–520` 预投组检查完整，挂起组只检查完成、长度和 flags，错前缀或来源仍能过。`:523–539` 新建了描述符并手填旧标志，没有复用。`W:317 / L:317` 为执行入口，不是上述缺失字段的实值。
    - **修法**：预投组确认 `012345678` 的 9 字节已可读再发起。挂起组使用独立 4 字节缓冲和非零错误来源哨兵，空队列先发起 `async_recvmmsg_from_some`，确认回调 0，再 `post` 原生投递 `012345678`（核发送 9 字节）。两组逐一核真实前缀、来源、长度和 flags。随后换另一只动态端口的 sender 发 `ok!`，在**同一挂起组数组、同一槽和缓冲**上再收，不重建、不重设元数据，换独立完成记录，复用已停止的 io 前 `restart()`。每次均用对应发送方的完整 `local_endpoint()` 核来源，防止复用时沿用旧来源。
    - **验证与预期**：按[共用验证](../flash-final.md#repair)核 `mmsg.J03`。预投、挂起均一次 `(ok,1)`、`0123`、4、精确 `message_truncated`、来源相符；复用前读到旧截断标记，复用后一次 `(ok,1)`、`ok!`、3、flags=0、来源相符。两条截断路径各自判错，不用预投结果替代挂起结果。
  - **[FINAL-R2 · J03-FA 功能 PASS](../flash-final.md#r2-review)**：W321–323 / L321–323，截断 flags 分别为 32768 / 32，复用后清零且来源端口已变。
  - [ ] `J03-FA3` <a id="j03-fa3"></a>**P2-02 · 保留双路径与复用，只补打印** · 前置 [J02-FA3](#j02-fa3) · 双端 · 仅 `tests/udp_loopback.cpp::run_j03`。
    - **问题与证据**：E `:633–637,685–689,731–734` 的 flags 和来源等部分字段已取实值，但次数、条数、长度、前缀和复用后的尾字节仍写在字面量内。
    - **修法**：保存每次发起返回时的 `st.calls`，记录实际发送长度 `sent` 或 `posted_sent`，从完成后的 `st`、`msgs[0]`、`storage` 取实际结果；复用前保留旧 flags，复用后只将前三字节算作新包内容，另记 `storage[3]`。完成次数不符时同步打印次数。不得另建复用槽、清旧标志或再投一包。
    - **验证与预期**：按[FA3 共用验证](../flash-final.md#r3-repair)核 `mmsg.J03` 三条场景记录。均 `0→1`、`(ok,1)`；前两条发 9、收 `0123/4`、平台 `message_truncated` 和正确来源，第三条发 3、收 `ok!/3`、尾字节 `3`、flags 清零、来源换端口。下一张 [I07-FA3](05-iocp.md#i07-fa3)。
  - **[FINAL-R3 · J03-FA3 功能 PASS，诊断退回](../flash-final.md#r3-review)**：预投、挂起、复用均有独立断言，保留真实发送方、同一槽和旧尾字节。
  - [ ] `J03-FA4` <a id="j03-fa4"></a>**P2-01 · 纠正 flags 参数次序与换源方向** · 前置 [FA10-C](../flash-final.md#fa10-c) · 双端 · 仅 `tests/udp_loopback.cpp::run_j03`。
    - **问题与证据**：R3 `:899–908,954–963` 两次把常量传给 `flags`、把 `fl` 传给 `expected_flags`，成功时二者相等，日志看不出反置。`:1023–1034` 用 `src == old_source` 表示“已改变”。W325 端口 49513→49515、L325 端口 36217→39527，却都输出 `source_changed=0`，两端 Release 同样出错。
    - **修法**：`queued-trunc` 和 `pending-trunc` 按格式串先传实测 `fl`，再传 `static_cast<unsigned>(asio::mmsg::message_truncated)`。`reuse` 在重新发起前按值保留旧来源，完成后用新旧来源**不等**得出 `source_changed`，按 `%d` 传 1 或 0；继续独立检查新来源等于 `sender2_ep`。不把新旧不同写死为 1，不改发送端口或清空旧槽。
    - **验证与预期**：按[FA4 共用验证](../flash-final.md#r4-repair)核 `mmsg.J03` 四个配置位置。预投和挂起均 `0→1`、`(ok,1)`、`0123/4`，flags 等于本平台截断常量；复用 `ok!/3`、尾字节 `3`、flags=0、两端点不同、`source_changed=1`。静态推演若截断实值为 0，应报 `flags=0`、期望仍为平台常量且非零退出；若旧来源未更新，应报 `source_changed=0` 并拒绝。下一张 [G11-FA4](07-algorithms.md#g11-fa4)。
  - **[FINAL-R4 · J03-FA4 PASS](../flash-final.md#r4-review)**：F 双端 Debug、Release 均见 W323–325 / L323–325。预投、挂起均 `0→1`、`(ok,1)`、`0123/4`，实测与期望 flags 在 W 均为 32768、L 均为 32。复用 `ok!/3`、尾字节 `3`、flags=0，四次均换源且 `source_changed=1`。`tests/udp_loopback.cpp:906,961,1034` 核实先 `fl` 后常量、按新旧来源不等显示。静态推演：错 flags 分别返回 5、14，旧来源未换显示 0 并由新端点断言返回 26。无需调整原字节格式。
- [ ] `J04` 非零 flags（含 `message_peek`）覆盖同步/异步、收/发 → 均为 `invalid_argument,0`；通过原生对端验证未发送、未消费，描述符不变；另测空批成功和未打开的非空批 `bad_descriptor`。
  - [ ] `J04-FA` <a id="j04-fa"></a>**P2-01b · 非法 flags 返回后立即查快照** · 前置 [J02-FA](#j02-fa) · 两端 · 仅 `tests/udp_loopback.cpp::run_j04`。
    - **问题与证据**：首轮 `:558–632` 发送 bytes 初值为零，清零不可见；同步接收只验 bytes，异步接收随即复用原数组，成功结果可能覆盖错误写回。`W:324 / L:324`。
    - **修法**：保留 `message_peek` 的同步/异步发送与接收四组，以及空批、关闭对照。发送设非零 bytes，留存实际 destination；接收设非零 bytes、flags、独立来源，逐字段存值。错误完成后、任何复用前比较快照；每个发送组立即原生反查对端无包。两个接收组各自预投 `pek` 并确认可读，错误完成后用独立缓冲原生反查 `pek`、长度 3 及来源。反查后恢复原阻塞模式再开始下一组。
    - **验证与预期**：按[共用验证](../flash-final.md#repair)核 `mmsg.J04`。四组均 `(invalid_argument,0)`，适用字段全部未变；发送后对端 `would_block`，接收后原包可读且只读一次，再读 `would_block`。空批 `(ok,0)`、关闭非空 `(bad_descriptor,0)` 不回退。完成后按[当前派发顺序](../flash-final.md#dispatch)进入新 FA01，不继续 J05。
  - **[FINAL-R2 · J04-FA 功能 PASS](../flash-final.md#r2-review)**：E `:779–795,808–830,853–878,901–932` 已在复用前比较快照并独立反查队列。W331 / L331 仅为固定汇总。
  - [ ] `J04-FA3` <a id="j04-fa3"></a>**P2-02 · 错误快照和反查实值** · 前置 [G11-FA3](07-algorithms.md#g11-fa3) · 双端 · 仅 `tests/udp_loopback.cpp::run_j04`。
    - **问题与证据**：E `:961–965` 固定输出六组结论；`:842–844,890–892` 失败时重新取 `available()`，`:870–872,924–926` 内容错时未输出实际内容。
    - **修法**：六组分别在作用域内输出原调用 ec、条数、适用回调次数。四个 peek 组对照调用前与错误完成后的字段值：发送看 bytes、destination，接收看 bytes、flags、source。接收组就绪长度只取一次；第一次原生读取后立刻保存 ec、长度、内容和来源，第二次另记 ec。保留空批和关闭对照，不重新发起或多读一次。
    - **验证与预期**：按[FA3 共用验证](../flash-final.md#r3-repair)核 `mmsg.J04`。四个 peek 组均 `(invalid_argument,0)`，异步两组各 `0→1` 次，快照与入参一致；发送后原生读 `would_block`，接收后原生读 `pek/3`、来源正确，再读 `would_block`。空批 `(ok,0)`、关闭 `(bad_descriptor,0)`。这是最后一张改码卡，完成[冻结前核对](../flash-final.md#r3-repair)后才进入 [FA01](../flash-final.md#fa01)。
  - **[FINAL-R3 · J04-FA3 PASS](../flash-final.md#r3-review)**：W333–338 / L333–338，四个非法 flags 场景均拒绝且快照不变，两次反查分开记录，空批与关闭对照有效。FINAL-R4 不改本函数，不从这里进入 FA01。
- [ ] `J05` 发起挂起接收，分别调用 `socket.cancel()`、`socket.close()` → 恰好一次 `operation_aborted,0`。再分别用单操作 `terminal/partial/total` 验证原语三档均响应；signal 必须保持存活。
- [ ] `J06` 未唤醒读直接 abandon → 回调 0、元数据保持哨兵、捕获对象释放、分配配平。对照 `stop/restart/run` 不等于 destroy。
- [ ] `J07` 预排队读在发起期已成功，默认完成入队但不 run 就析构 → 未提交 bytes、flags、source，不能要求 payload 未被内核写入。正对照驱动一次应完整提交。Windows 还要覆盖下一节的旧 socket 竞态。
- [ ] `J08` 挂起一包后在同一串行上下文执行 `socket.non_blocking(false)`，再发 1 包 → 立即完成 1，不等尾包；Windows 证明底层模式确实已清除且未注册 `select_reactor`。epoll 仍按 `MSG_DONTWAIT` 尝试。
- [ ] `J09` 先挂读再发带序号新包 → 两个方向互不干扰，后续再读仍可用。Windows 额外在已有读完成后、派发前关闭重开，按下节严格验旧包/新包。完成本平台全套回归和独立复核。

### Windows J07/J09：如何证明“内核已完成、尚未派发”

2026-12-17 修订：按 [FJ03 的操作顺序](../flash-fix/04-io.md#fj03)验证双通知。默认 `hEvent == nullptr` 时，未出队的 IOCP 状态块可能仍显示 pending，不能把轮询 996 作为完成判据。只允许在 `tests/udp_loopback.cpp` 的测试夹具里设置事件，不改生产 op 或 Asio。

1. 测试 handler 用 `cancellation_slot_type` 和 `get_cancellation_slot()` 提供 `observed_slot`，转发 `is_connected()` 和 `emplace<T>`。在真实 `emplace` 已构造 **IOCP 取消代理**、尚未返回 `T&` 时，把代理的 OVERLAPPED 基类地址记到外层共享记录，为其 `hEvent` 设置独立、初始未触发的手动复位事件，句柄最低位保持 0。事件和 signal 在所有退出路径上都活过 context 销毁。
2. 单线程不驱动 io，空读挂起后确认已捕获一次、事件尚未触发，再投旧包。等事件至多 2 秒，触发后在 close 前用旧句柄和代理地址调用 `WSAGetOverlappedResult(...,FALSE,...)`，须成功、长度匹配且回调 0。此后不再访问代理。测试不得取走或重投 IOCP 完成包。先用独立正对照证明随后 `io.run()` 能收到一次原生成功完成，否则停止，不做后续验收。
3. 另起独立场景重做以上前置：[J07](../flash-fix/04-io.md#fj04) 此时不 run 直接销毁，检查未回调、未提交元数据；[J09](../flash-fix/04-io.md#fj05) 在同一 socket 对象上 close/open/bind 到动态端口，投递不同的新包，最后才 run。旧回调只报告旧包 1；新包用独立原生非阻塞接收验证仍在。测试是防御性反例，不鼓励应用违反借用合同。
4. [J08](../flash-fix/04-io.md#fj06) 只捕获代理以证明进入 Slot-0，保留原生空 `hEvent`，不等待或查询事件。组合算法不用此观察器，轮间检测用 Q03。每个 Windows 生命周期测试结束时检查 `!asio::has_service<asio::detail::select_reactor>(io)`（在 context 销毁前）。它只说明没有注册该服务。

## 编译边界（M3 的 G14，M4 的 X 组复验）

- 普通公共头由 include guard 保护。所有模板定义、模板 `.ipp` 和 header 内非模板 `inline` 函数始终可见。仅非模板、非 inline 的系统调用适配函数在 `detail/mmsg_ops.hpp` 以 `ASIO_DECL` 声明，`detail/impl/mmsg_ops.ipp` 定义，header-only 时由声明头包含。不要把 service 类模板定义只塞进实现 TU。
- `impl/src.hpp` 用 guard，拒绝 `ASIO_HEADER_ONLY`；按顺序包含 `<asio/impl/src.hpp>`、`<mmsg/mmsg.hpp>`、`<mmsg/detail/impl/mmsg_ops.ipp>`。Asio 的入口设置 `ASIO_SOURCE`。分离模式所有 TU 一致定义 `ASIO_SEPARATE_COMPILATION`，仅一个 `.cpp` 首先包含 `<mmsg/impl/src.hpp>`，不要再编译第二份 Asio 实现。此方案面向计划内两种模式，不承诺动态库导出。
- `tests/mmsg_instantiations.cpp` 定义 `exercise_primitives()`，真实调用四组同步/异步原语，另一 TU `tests/composed_instantiations.cpp` 定义 `exercise_algorithms()` 调四组同步/异步组合入口；两者只通过公共伞头和 Asio 公共头使用扩展。`tests/consumer/main.cpp` 调二者并核对结果；`tests/consumer/src.cpp` 是分离模式唯一实现 TU。要编译函数体并产生链接引用，不能只写 `decltype/requires`。

## X · M4 交付（前置 Q 和 M4 授权）

> **2026-12-22 · [FINAL-R4 独立复审通过](../flash-final.md#r4-decision)**：候选 F 已完成 X01–06、X08 的双端验证及 X07 的 Android 交叉编译链接，Android 运行 NOT-RUN。[FA10-C 四项偏差](../flash-final.md#fa10-c-handoff)仅本轮按例外关闭。以下为原合同，不从本节重启构建、测试或设备操作。

只改 `tests/CMakeLists.txt`、前述实例化和 consumer 文件、必要的根构建配置与 README 交付说明。X 是构建/平台任务，不自动添加 `mmsg.X..` 空测试；X01–X04 为准备，之后各平台可独立取证。每一项保存实际命令、配置、构建/链接和运行结果；跨平台未执行不能勾选。不得借用本机已有编译产物。

- [ ] `X01` 写 `exercise_primitives`、只调用它的 `consumer/main.cpp` 及 `consumer.header_only` 构建目标 → 四个方向均输出实际链接引用并运行，已连接和非连接分开，核对返回条数和内容。
- [ ] `X02` 加 `exercise_algorithms` 并从 main 调用 → 同步和异步四方向，至少一次调用带完成条件，至少一次真实协程消费，不以空批替代所有实例。
- [ ] `X03` 单独配置和运行 header-only 多 TU 消费者 `consumer.header_only` → 两个 TU 都包含公共伞头，链接、执行无重复符号；不引用 src.cpp。
- [ ] `X04` 新建分离编译消费者 `consumer.separate` → 同样源码另加唯一 src.cpp，所有 TU 宏一致，链接且实际执行；去掉唯一实现 TU 的受控副本应链接失败。
- [ ] `X05` 在空构建目录按根 README 做 Windows x64 IOCP 配置、编译、CTest → M0–M3 所有适用卡和两个消费者通过。记录编译器、SDK、`_WIN32_WINNT`、构建模式及真实用例数。
- [ ] `X06` Linux AArch64 epoll 原生构建并执行同样用例 → 真实 `sendmmsg/recvmmsg` 入口及所有适用用例通过，记录架构、编译器、libc、内核；x64 的结果只能单列。
- [ ] `X07` Android 官方 NDK CMake toolchain 独立交叉编译 → 两个消费者链接成功，记录 NDK、API level、`arm64-v8a` 和符号可用性。无设备时只报告编译与链接，运行 NOT-RUN。
- [ ] `X08` 干净父工程只用 `add_subdirectory` 和 `target_link_libraries(... PRIVATE mmsg::mmsg)`，分别用默认子模块和显式同版 `MMSG_ASIO_INCLUDE_DIR` → 父工程 C++17 保持，消费目标获得 C++20，`BUILD_TESTING=ON/OFF` 均不引入子项目测试；OFF 不记成运行 PASS。
- [ ] `X09` 对照主计划核查全部授权阶段证据、独立复审、未跑平台和遗留问题 → README 与验收记录一致，未达平台门禁不得宣布跨平台 PASS 或业务性能收益。
  - **FINAL-R4 · 已授权并记录**：[FX06-FINAL-R4](../flash-final.md#fx06-final-r4) 已独立判定 PASS；用户另行明确授权后，[FX07](../flash-final.md#fx07) 已完成最终文档收尾（见[主计划验收记录](../udp-mmsg-extension-plan.md#current-status-2026-12-22)）。仅记录，未改代码、未重建、未补跑、未重冻、未提交或发布；Android 运行 NOT-RUN，历史失败与例外保留。

Android 交叉编译命令示例（环境变量由执行环境提供，`ANDROID_PLATFORM` 传 `android-<实际级别>`）：

```sh
cmake -S tests/consumer -B build/android-consumer -G Ninja \
  -DCMAKE_TOOLCHAIN_FILE="$ANDROID_NDK_HOME/build/cmake/android.toolchain.cmake" \
  -DANDROID_ABI=arm64-v8a -DANDROID_PLATFORM="$ANDROID_PLATFORM" -DBUILD_TESTING=ON
cmake --build build/android-consumer
```

## 阶段复核的最小交接

独立只读复核者只拿仓库、目标卡、候选和运行命令，不继承执行者结论。逐项确认生产入口、失败断言、正反对照、是否存在固定睡眠/未执行/错误吞掉。至少回答这些错误分别由哪张卡发现：把 k 当 bytes、只读首包、丢第 65 段、默认立即重入、销毁仍回填、IOCP 提交错误地址、跳过取消过滤、按 offered 而非 k 前移、重复链接实现。推演与实际变异分开报告。任何 BLOCK 必须修复并复审；未独立复核不能关闭阶段。
