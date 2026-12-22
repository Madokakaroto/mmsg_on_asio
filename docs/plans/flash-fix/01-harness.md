# FH · 先让协程和 token 测试可信

[执行入口、命令和回报模板](README.md) · 原合同 [T](../execution/06-connected.md)、[Q05](../execution/07-algorithms.md)、[X02](../execution/08-acceptance.md)。本组只改测试。`co_spawn(io, callable, done)` 和 `co_spawn(io, callable(), done)` 的闭包寿命不同；优先用具名协程，引用参数只指向跑完之前保证存活的对象，跨挂起点临时值按值传入。

<a id="fh01"></a>
- [ ] `FH01` **T03：修正异常路径的协程寿命** · 前置：FB01 · 文件：`tests/tokens.cpp`。
  - **问题**：非法 flags 用例可能在读到错误码之前访问已销毁的闭包；成功路径也不能用静默 `co_return` 代替检查失败。
  - **证据**：[VFY01](../../reviews/2026-12-17-flash-review.md#vfy01)，`run_t03:157–223`、`run_case:42–61`。异常分支先调用 `[&]...}()`，后执行 `io.run()`。
  - **修法**：提取 `awaitable<void> t03_invalid_flags(...)`，按值接收 view 和目标地址，payload、tx 放在协程帧里；调用带 flags=1 的 `async_sendmmsg_to_some`。复用 `run_case` 捕获异常，在外层按 `asio::system_error` 与精确错误码判定。让 `run_case` 在重抛前先写完成计数并拒绝 `done!=1`；成功收发用错误分支抛异常或外部计数，不靠提前返回。保留原收包内容检查。
  - **验证**：跑 T03，再跑 T01–T11。对照合法 flags=0 的发送不能被判成预期异常；检查意外异常会令测试非零，手工核对不再持有临时闭包。
  - **预期**：正常链收发各 1 条、内容 `awt`；错误链只完成一次且精确为 `invalid_argument`。无异常、其他异常或未恢复都不能通过。

<a id="fh02"></a>
- [ ] `FH02` **X02：让两个消费者模式安全执行协程** · 前置：FB01 · 文件：`tests/composed_instantiations.cpp`。
  - **问题**：公共消费者使用同一个悬垂闭包，header-only 和 separate 同时绿也不排除未定义行为。
  - **证据**：[VFY01](../../reviews/2026-12-17-flash-review.md#vfy01)，`exercise_algorithms:134–170`，`co_spawn` 和 `io.run()` 是两条语句。
  - **修法**：在匿名命名空间定义 `awaitable<void> exercise_connected_async(...)`，view 按值、tx/rx 与结果按引用，均由 `exercise_algorithms` 外层持有。保留真实 `async_sendmmsg` + `use_awaitable`、`async_recvmmsg` + `as_tuple`。接收错误必须传递；最终 handler 保存异常及次数，`exercise_algorithms()` 在任何不符时返回 false。补齐直接使用的标准头，不引入 detail 测试替身。
  - **验证**：按入口重新构建 `<C>` 并跑 `consumer.header_only`、`consumer.separate`，核对两者都链接本 TU。自检将结果判定函数输入异常或完成 0 次时拒绝；若可用，在优化构建复跑，不能把无崩溃当作寿命证明。
  - **预期**：两种模式都实际恢复一次，收发分别为 1，payload 为 `z1`，异常或错误计数能传到进程退出码。

<a id="fh03"></a>
- [ ] `FH03` **Q05：移除五处短命闭包并统一检查异常** · 前置：FH01 · 文件：`tests/composed_loopback.cpp`。
  - **问题**：`use_awaitable`、`cancel_after/as_tuple`、`redirect_error`、`||`、`&&` 的捕获闭包已销毁或异常被忽略，`ok=true` 允许未执行检查时通过。
  - **证据**：[VFY01](../../reviews/2026-12-17-flash-review.md#vfy01)、[VFY02](../../reviews/2026-12-17-flash-review.md#vfy02)，`run_q05:461–580`。
  - **修法**：局部测试辅助 `run_checked(io, factory)` 接收返回 awaitable 的函数对象，**将 factory 本身按值交给 co_spawn**，或传具名协程返回的 awaitable；统一记录 `done`、`exception_ptr`，驱动至完成并检查一次，异常重抛。每个子场景设置初始未完成状态，在所有断言通过后写成功。`&&` 的对端改原生异步收后发，外层持有 endpoint 和存储，不能在同一 worker 里同步等包。
  - **验证**：跑 Q05。用一个具名测试协程在 `co_await asio::post(...)` 后抛出标记异常，单独断言辅助函数将同一异常传播出来，不能污染正常用例。核对五条路径都被调用。
  - **预期**：每个场景外层恰好一次；取消得 `operation_aborted,0`，重试成功 1，定时器赢得 `||`，`&&` 收发各 1 且回送内容正确；任何意外异常使 Q05 失败。

<a id="fh04"></a>
- [ ] `FH04` **Q05：证明跨轮恢复和 strand 传播** · 前置：FH03 · 文件：`tests/composed_loopback.cpp`。
  - **问题**：`transfer_exactly(2)` 约束累计数，不保证经历两次原语调用；单包 strand 测不到续轮。
  - **证据**：[VFY02](../../reviews/2026-12-17-flash-review.md#vfy02)，`run_q05:416–469,584–609`。两个包均提前进入队列，strand 分支丢弃 ec/n。
  - **修法**：用已有 `step_probe` 或共享记录的条件函数，每次返回 1，记录 total、ec 和执行位置。临时 view + deferred、use_awaitable、strand 三个子场景各收两条不同内容；至少一组在观察到 `total==1` 时 post 投第二包，不在条件内同步发。strand 组从同一 strand 发起，记录续轮条件和最终 handler 的 `running_in_this_thread()`；deferred 组记录真正启动前条件次数为零。
  - **验证**：跑 Q05、G07、G09。分别断言条件轨迹、两槽内容和源、最终次数，不能仅检查 `n==2`。向轨迹判定器输入 `[0]` 和重复 `[0,0]` 都应拒绝。
  - **预期**：两轮轨迹恰为 `[0,1]`，每次 ec 为空，外层只收到一次 `({},2)` 或等价协程结果；首包在第二包发出前已提交，strand 分支无逸出。
  - **2026-12-18 · FX06 追补（P1-01，待修）**：`tests/composed_loopback.cpp:95–106,1074–1098` 中 `strand_probe::in_strand` 属于条件对象本身。算法按值接收条件，实际执行的是状态机内的副本；外层遍历的是空 vector。即使第 2 轮离开 strand，原检查也能通过。
    - **补修**：只改本文件。给 `probe_record` 加 `in_strand`，由 `strand_probe::operator()` 经 `rec` 同步记录 total、ec 和执行位置，删除副本私有的位置记录。只在 strand 子例要求位置记录；`run_q05` 的 deferred、awaitable、strand 三组都按槽检查实际发送方、长度和内容。保留最终 handler 独立的位置检查。
    - **验证与预期**：给同一个位置判定函数喂 `[]`、`[1]`、`[1,0]`、`[0,1]`，均须拒绝；真实 Q05 必须恰为 `[1,1]`，对应进度 `[0,1]`、两次无错、最终仅一次 `({},2)`。失败打印实际轨迹并非零退出。跑 Debug Q05、G07、G09 和 Release Q05。
  - **S53 · PASS（strand 与槽检查）**：`W/Q05:16`、`L/Q05:16`，双端 `build/fx06-release/Testing/Temporary/LastTest.log:25` 均报告 `[0,1] / [1,1] / (ok,2) / on_strand=1`。`composed_loopback.cpp:103–122,1431–1468` 已从外部记录判定，不重写探针。
  - [ ] `FH04-R2` <a id="fh04-r2"></a>**只补 Q05 的实值输出** · 前置：S53 · 双端 · 仅 `tests/composed_loopback.cpp::run_q05` 与局部诊断函数。
    - **问题与证据**：`:1190–1213` 自检失败裸返回；`:1440–1468` 错误时缺完整轨迹，成功时直接打印固定 `totals/location/on_strand`。
    - **修法**：格式化真实 `rec.totals/errors/in_strand` 和最终 calls、位置、ec/n；deferred、awaitable、strand 的槽不符时同时打印期望与实际内容、来源、长度。每个坏样本标明输入、预期拒绝、实际判定，不把空位置记录强加给非 strand 场景。
    - **验证与预期**：跑 Debug Q05、G07、G09 和 Release Q05。原四种坏位置样本均拒绝，正确 `[1,1]` 接受；真实两轮无错，保留三组各自 payload 和最终一次完成。不得改已有协程及调度语义。
  - **[R2-53](09-fx06-r3.md#r2-53) · FH04-R2 PASS**：`W:799–811`、`L:791–803` 坏位置样本被拒；正式 `totals=[0,1] location=[1,1] on_strand=1`，结束一次 `(ok,2)`。双端 Release Q05 一并保留，不改 probe。

<a id="fh05"></a>
- [ ] `FH05` **T04：先适配 socket，再由 CTAD 构造 view** · 前置：FH01 · 文件：`tests/tokens.cpp`。
  - **问题**：原 T04 与 T05 走相同的 view 适配路径，无法发现构造时丢失默认 executor。
  - **证据**：[VFY03](../../reviews/2026-12-17-flash-review.md#vfy03)，`run_t04:226–262` 和 `run_t05` 对比。
  - **修法**：对两只尚未被 view 借用的 socket 分别调用 `asio::use_awaitable_t<>::as_default_on(std::move(s))`。从适配后 socket 左值构造 `asio::mmsg::basic_mmsg_socket_view v(adapted)`；静态比较 view 与适配后 socket 的 `executor_type`。用适配后接收端的 `local_endpoint()`，不读 moved-from 对象。保留 T05 的三种 view 适配。
  - **验证**：跑 T04、T05。T04 两个 `co_await` 必须不传 token；记录每次返回条数、回写数组和完成次数，不能用显式 `use_awaitable` 补救错误推导。
  - **预期**：两端 executor 类型分别一致，收发各 1、内容 `mv`，只完成一次；T05 继续覆盖不移动 socket 的另一条路径。

<a id="fh06"></a>
- [ ] `FH06` **T01/T02：用非空队列区分创建和启动** · 前置：FH05 · 文件：`tests/tokens.cpp`。
  - **问题**：创建 deferred 时队列为空，未启动就销毁后的空读无法证明没有提前消费。
  - **证据**：[VFY18](../../reviews/2026-12-17-flash-review.md#vfy18)，`run_t01:63–89`、`run_t02:91–154`。
  - **修法**：先投一条可识别的非空包，以有限期 `available(ec)` 确认可读。T01 从临时 view 创建默认 op；在启动前核对队列仍可读、原数组哨兵未变，再显式启动并记录 ec/n。T02 另开场景，让显式 deferred 不启动即销毁，随后用原生非阻塞接收取回同一包；再验证存活 vector、临时 span 的真正启动。补依赖模板中的 `requires` 负例，拒绝临时 owning vector。
  - **验证**：跑 T01、T02。比较创建前、启动前和完成后状态，验证后续无法再读出相同包。对照不要拿零字节包做可读性证明。
  - **预期**：未启动不写回、不偷包；已启动每次回调一次 `({},1)`，原始存储与内容精确匹配；非法范围编译期不可调用。
