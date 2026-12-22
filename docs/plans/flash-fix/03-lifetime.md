# FL · handler、work 和关联特征

[执行入口](README.md) · [A 完成协议](../execution/03-async.md) · [G08 状态机](../execution/07-algorithms.md)。只有 FL01、FL02 允许修改生产代码。区分 `delivery::abandon`（不回调）、普通完成（关联 executor）和显式 immediate（允许内联）。外部观察器不得自己持有额外 work 或被测资源的最后一个强引用。

<a id="fl01"></a>
- [ ] `FL01` **A02：令 work 覆盖局部 handler 的析构** · 前置：FB01 · 文件：`detail/completion.hpp`、`tests/op_lifetime.cpp`。
  - **问题**：abandon 时 `p.reset()` 随 op 释放关联 work，早于局部 handler 的析构。
  - **证据**：[P2-01](../../reviews/2026-12-17-flash-review.md#p2-01)，对照 `A/detail/reactive_socket_recvfrom_op.hpp:129–149`；`test_op` 已有真实 `handler_work`，不必模拟完成器。
  - **修法**：先在 A02 用 `allocate_op`，I/O executor 来自 `io`，通过 `bind_executor` 关联另一只新建 `other` 的**未跟踪** executor。move-only handler 独占一个析构观察对象，仅最后的拥有者记录 `other.stopped()`、`g_op_alive`；不另建 guard。生产 `finish_op` 建立 ptr 后先将 `o->work_` 移入一个局部 `handler_work`，声明顺序早于 `local`/binder。abandon 仍搬 handler、重绑 `p.h`、`p.reset()`、返回；normal 复用该 work，immediate 由其移动构造，禁止二次移动 op 成员。
  - **验证**：`destroy()` 前 `other` 在无队列任务时 `poll()` 返回 0 但有 work、未停止；销毁观察点应已释放 op 且 `other` 仍未停止，离开 `destroy()` 后最后 work 释放，`other.run()` 有界返回。对照没有 guard 的空 context 会停止。记录旧顺序实际观察；若该 executor 不提供可区分结果，改用记录 tracked work 释放顺序的测试 executor，不能删掉顺序判据。跑 A01–A04、J06、J07、Q07。
  - **预期**：顺序为 op 释放 → 最终 handler 资源析构 → 最后 work 释放；resolve、commit、用户回调均 0，分配配平。正常和 immediate 仍在释放 op 后恰好回调一次。
  - [ ] `FL01-R2` <a id="fl01-r2"></a>**A02 · 只补 work 时序实值** · 前置：S53 · 双端 · 仅 `tests/op_lifetime.cpp::run_a02`。
    - **问题与证据**：`op_lifetime.cpp:278–315` 的析构采样与顺序断言已存在；`W/full:55` 只有进程结果，不能把源码预期当实测。不要动 `finish_op` 或新增 work guard。
    - **修法**：保留原来唯一一次 `poll()`，缓存返回值、销毁前 `other.stopped()`、空 context 对照值。`destroy()` 返回后一次打印这些值、外部保存的 `op_alive_at_destroy`、`stopped_at_destroy`、析构次数、此时的 `other.stopped()` 及 resolve/commit/calls；不要在析构回调内输出或读已释放的 op。
    - **验证与预期**：跑 A01–A04、J06、J07、Q07。无任务时 poll=0，空对照停止；被测 context 停止状态按销毁前/handler 析构时/销毁后为 `0/0/1`，析构时 op 存活数 0，析构 1 次，resolve/commit/calls 全 0。任一不符打印两组实际状态并非零退出。
  - **[R2-53](09-fx06-r3.md#r2-53) · FL01-R2 PASS**：`W:236`、`L:236` 停止状态 `0/0/1`，析构时 op 已释放、work 仍在，析构一次，resolve/commit/calls 均 0。保留真实时序。

<a id="fl02"></a>
- [ ] `FL02` **G08：首轮查询用户 continuation，续轮固定 true** · 前置：FI01 · 文件：`detail/composed.hpp`、`tests/algorithms.cpp`。
  - **问题**：初次发起前提前清掉 `first_`，真实 Service 永远问不到原 handler 的 continuation hook。
  - **证据**：[P1-03](../../reviews/2026-12-17-flash-review.md#p1-03)、[VFY04](../../reviews/2026-12-17-flash-review.md#vfy04)，`advance:227`、子回调 `:234` 和 ADL hook `:275–280`。
  - **修法**：在测试匿名命名空间定义 `continuation_probe` 及同命名空间 `asio_handler_is_continuation(continuation_probe*)`；外部记录查询次数、查询时最近的条件 total、配置的返回值。先用未启动的生产 `batch_op` 调实际 ADL hook 验 false/true 转发，另用真实组合接收两包、每轮限 1，通过两个 Service 自己的查询捕获 RED。生产只去掉 `advance` 中发起前的赋值，保留子回调入口 `first_=false`。不要在 `std::move(*this)` 后读写成员。
  - **验证**：在默认 `ASIO_HAS_HANDLER_HOOKS` 下分两次配置 false/true；条件记录 `[0,1]`、第一轮发起同步返回前用户已被询问、第二轮不再询问。若测试配置禁用 hooks，明确报告不可验证，不能当通过。跑 G07–G09、Q01、Q02。
  - **预期**：两种配置均仅在首轮查询用户，续轮走 continuation 路径，用户最终仅收到一次 `({},2)`；恢复旧赋值会使首轮查询次数为 0。
  - **2026-12-18 · FX06 追补（P1-03，待修）**：`tests/algorithms.cpp:621–669` 只在 `io.run()` 后查次数和查询时的 total。“先问用户，再忽略答案，恒返 true”仍可通过。生产代码已转发返回值，本轮只改测试。
    - **补修**：在 `run_g08` 中对 false、true 各建一只未启动的真实 `batch_op`，用未限定调用 `asio_handler_is_continuation(&op)` 触发 ADL，比较返回值与配置，并查用户 hook 恰被问一次。不要直接调用 `continuation_probe*` 的重载来代测。另用全新的记录跑已有两包、轮限 1 的公共 API 场景，条件逐次追加 total。
    - **验证与预期**：发起返回、尚未 `run` 时查询已为 1、查询轨迹 `[0]`、最终回调 0；`run` 后查询仍为 1、条件轨迹 `[0,1]`、最终一次 `({},2)`。恒真必须在 false 组失败，恒假必须在 true 组失败，未查询或续轮再查询亦失败。跑 G07–G09、Q01、Q02，分开报告直接返回值和 Service 查询次数。
  - **S53 · PASS（首轮区分能力）**：`algorithms.cpp:766–790` 已比较未启动 op 的真实 ADL 返回值；`W/G08:17–18`、`L/G08:17–18` 两配置均报告查询一次、`[0] → [0,1]`、最终 `(ok,2)`。直接返回值目前只有断言，没有单独的成功日志。
  - [ ] `FL02-R2` <a id="fl02-r2"></a>**G08 · 分开输出直接 ADL 和公共 API 两份记录** · 前置：S53 · 双端 · 仅 `tests/algorithms.cpp::run_g08` 的 continuation 组。
    - **问题与证据**：`:743–745,769–771,882–886` 在不可测/非首轮时裸返回，成功行把查询次数和轨迹写成常量。
    - **修法**：只调用一次现有 hook，打印 `configured/got/queries/is_first_round`；API 组保存发起返回时的查询数和回调数，结束后遍历输出两份真实 vector、ec/n 和 calls。禁用 hooks 必须明确失败。不得为打印再问一次 hook。
    - **验证与预期**：跑 G07–G09、Q01、Q02。两条直接记录分别 `0→0`、`1→1`，均问 1 次；两条 API 记录发起时查询 1、回调 0，结束仍查 1 次、轨迹 `[0]` 与 `[0,1]`、回调一次成功 2 条。保留原有不等即失败的分支。
  - **[R2-53](09-fx06-r3.md#r2-53) · FL02-R2 PASS**：`W:643–648`、`L:635–640` 直接 ADL 为 `0→0`、`1→1`，公共 API 各问一次，查询轨迹 `[0]`、条件 `[0,1]`，最终 `(ok,2)`。G13 追补不改 G08。

<a id="fl03"></a>
- [ ] `FL03` **G08：验证实际关联对象及过滤后的子 slot** · 前置：FL02 · 文件：`tests/algorithms.cpp`。
  - **问题**：只比较 `decltype` 不能区分同类型的两个 strand，`is_connected()` 不能区分原始 slot 与过滤子 slot。
  - **证据**：[VFY04](../../reviews/2026-12-17-flash-review.md#vfy04)，`run_g08:379–417`；`detail/composed.hpp` 有两个 `associator::get`，取消走 `base_from_cancellation_state`。
  - **修法**：建立同类型不同值的 strand A/B，handler 绑定 A、带外部身份的计数 allocator 和可区分的 immediate executor。对真实 `batch_op` 分别用不带候选、带 B/不同 allocator/不同 immediate 候选的 `get`，比较实际对象身份。另构造带父 signal 的新 op，通过 `asio::get_associated_cancellation_slot(op)` 取子 slot，在其上安装记录类型和次数的接收器；该 op 不再启动 I/O。不要在已有原语占用的 slot 上替换 handler。
  - **验证**：跑 G08、G07。确认 A≠B、allocator 身份不同；每个取消类型独立构造 signal/op。向父端分别 emit 纯 total、partial、terminal。用未过滤的独立 signal 作正对照，确认 total 真能被记录。
  - **预期**：两种 get 都选真实绑定值，子 slot 已连接且不同于父 slot；纯 total 不传下去，partial 和 terminal 各精确到达一次。不能仅验证返回类型。
  - **2026-12-18 · FX06 追补（待修，接 FL02）**：`tests/algorithms.cpp:50–72,475–523` 用不同元素类型的 allocator，共用静态计数且比较恒等。默认构造一个同类型 allocator 也能使全局计数加二。
    - **补修**：给 G08 单独定义带 `state*` 的测试 allocator，跨类型 rebind 保留指针，按指针比较；用同类型的 A、B 和不同外部状态，绑定 A、候选传 B。`get(op)` 和 `get(op,B)` 都要比较返回对象的状态地址，并分别申请、释放一次。保留 strand 和 immediate 对照；子 slot 通过 `asio::get_associated_cancellation_slot(op2)` 取得，验证真实关联查询路径。
    - **验证与预期**：先验证 A≠B、直接用 B 只动 B 的计数，再取基线；两次 get 的增量应为 A 分配/释放各 2、B 各 0。错误选 B 或无状态实例须在分配前判失败。跑 G08、G07，保留三类取消及未过滤对照。
  - **S53 · PASS（关联对象）**：`W/G08:16`、`L/G08:16` 均命中 A，增量 `A=2/2 B=0/0`；`algorithms.cpp:663–728` 静态核实经关联查询取得子 slot，并保留未过滤对照。
  - [ ] `FL03-R2` <a id="fl03-r2"></a>**G08 · 补身份及取消诊断** · 前置：FL02-R2（同一函数）· 双端 · 仅 `tests/algorithms.cpp::run_g08` 的关联组。
    - **问题与证据**：`:529–530,598–599,629–631,641–646,663–728` 存在常量输出和裸返回；无法从日志还原各次 emit 的实值。
    - **修法**：输出 A/B、两次 get 的 state 身份比较、直接 B 对照、基线差值和两个 executor 的匹配结果。每个 signal 单独记 connected、是否等于父 slot、emit 类型、到达类型与次数；过滤为零时打印 `none`。错误处带子场景、期望和实值；不改变绑定顺序和计数窗口。
    - **验证与预期**：跑 G07、G08、Q02。直接 B 仅 B 增 1/1；两个 get 后增量 A=2/2、B=0/0；子 slot 的 total/partial/terminal 次数分别 0/1/1，后两者类型保真，未过滤 total 为 1。
  - **[R2-53](09-fx06-r3.md#r2-53) · FL03-R2 PASS**：`W:630–642`、`L:622–634` 两种 get 均选 A，增量 A=2/2、B=0/0，子 slot 三组次数 0/1/1、原始对照 1。保留状态身份和过滤判定。

<a id="fl04"></a>
- [ ] `FL04` **T11：观察 move-only handler 的真实分配和释放** · 前置：FL01、FH06 · 文件：`tests/tokens.cpp` 和 `tests/support.hpp`（只放下游 FJ01、FQ05 复用的计数器）。
  - **问题**：T11 只有普通成功，不能证明 op allocator、释放先于回调及停机回收。
  - **证据**：[VFY05](../../reviews/2026-12-17-flash-review.md#vfy05)，`run_t11:594–630`；目前 `move_only::operator()` 忽略 ec/n。
  - **修法**：写支持 rebind 的 `tracking_allocator<T>`，所有副本引用外部 `allocation_log`，记录分配序号、地址、字节和释放事件。包装顺序为 move-only handler → `bind_executor(strand,...)` → `bind_allocator(...)` → 需要时 `bind_cancellation_slot(...)`。首次原语发起时标记实际 op 的分配序号，回调检查该序号已释放，不以“回调时所有分配为零”误判 strand 的调度分配。捕获独占资源并记录最后析构次数。
  - **验证**：三个独立 context 分别测预投成功、空读后 signal 取消、空读后直接析构。外层保留 signal、日志、缓冲和哨兵；每组核对分配非零、最终无活跃序号、资源析构一次。跑 T11、A02–A04、J05。去掉绑定的夹具对照不能产生被测 allocator 的 op 记录。
  - **预期**：成功 `({},1)`、取消 `(operation_aborted,0)` 均在正确 strand 仅一次且 op 释放在先；abandon 0 回调、不回填。三组都无未配平分配。该计数不证明 C09 的全局零分配。
  - **2026-12-18 · FX06 追补（P1-04，待修；本轮先做）**：`tests/tokens.cpp:1051–1148` 挑首个 `bytes>=sizeof(void*)` 的事件，可能认错调度分配。取消未判 `alloc_freed`；销毁仅判 `alive==0`，空日志也过，且缓冲与描述符先于 context 销毁。`unique_ptr<int>` 不能报告析构次数。
    1. **先补 `tests/support.hpp`**：`A/detail/handler_alloc_helpers.hpp:35–44` 将 allocator rebind 到 op 再 `allocate(1)`。让 `tracking_allocator<T>` 把 T 的类型标记写入事件，用测试侧类型特征只识别当前后端 `win_iocp_mmsg_op<…>` 或 `reactive_mmsg_op<…>`，其他类型记为非目标。提供按起始序号查目标事件和检查释放的方法；地址复用仍按独立序号区分。自检：空日志、只有调度分配、目标仍活跃必须拒绝；同址先释放再分配不能串号。供 FJ02、FJ04、FQ02、R08 复用。
    2. **再补 `run_t11`**：每组外层持有日志、signal、消息及存储、三字段快照、回调记录和析构次数，内层创建 context、socket、strand 和 handler。move-only handler 独占一个只在最后析构时递增外部计数的对象。发起返回时按本组起始序号锁定唯一目标 op；找不到或有歧义就失败。成功与取消回调入口都保存该序号已释放与否，返回后必须检查；销毁组不 run、不 cancel，内层退出后再读哨兵和日志。
    - **验证与预期**：三组各有目标 op，最终所有分配配平、独占资源恰析构 1 次。成功和取消分别一次 `({},1)`、`(operation_aborted,0)`，均在指定 strand 且 `alloc_freed==true`；销毁 0 回调、三字段未动。保留无绑定对照。跑 T11、A02–A04、J05–J07、Q07，打印每组目标序号、释放观察点和析构次数。
  - **S53 · 已通过部分**：`W/T11:16,20,24`、`L/T11:16,20,24` 分别记录 success/cancel 在回调入口已释放、destroy 回调 0，三组目标序号 1、最终释放、析构各 1。`support.hpp` 真实类型识别和序号自检保留。**这不证明销毁后元数据未提交。**
  - [ ] `FL04-R2` <a id="fl04-r2"></a>**P1 · T11 destroy：延长借用对象寿命并检查未提交** · 前置：S53 · 双端 · 仅 `tests/tokens.cpp::run_t11` 第 3 组。
    - **问题与证据**：`:1704–1711` 在 io 之后声明 `storage/rx`，逆序析构时它们先失效；`:1736–1768` 根本没读三字段。若 abandon 误写描述符，原日志仍可能全绿。
    - **修法**：在内层 `{ io, receiver, view, strand, handler }` **之前**构造 `storage`、`rx`，设首槽 `bytes=777, flags=55, source=loopback:9999` 并复制完整快照。内层发起空读，按原 `before` 锁唯一目标，退出前查未释放、资源未析构、0 回调；不发包、不 cancel、不 run。外层只读仍存活的状态，比对完整 endpoint、长度、flags 及原释放/配平/析构条件。输出前后实值，不要求 payload 不变。
    - **验证与预期**：用同一快照判定器分别改一字段，三个副本均拒绝；跑 T11、A02–A04、J05–J07、Q07。destroy 显示 `alive 1→0, calls 0→0, dtor 0→1`，三字段不变；success/cancel 与无绑定对照不退化。禁止改共享 allocator、生产头或用泄漏存储延寿。
  - **[R2-53](09-fx06-r3.md#r2-53) · FL04-R2 PASS**：`tests/tokens.cpp:2107–2189` 借用对象在外层；`W:567–570`、`L:559–562` 目标由活跃到释放，回调 0、析构 1，`777/55/loopback:9999` 前后不变。原 success/cancel 一并回归。

<a id="fl05"></a>
- [ ] `FL05` **T10：区分立即和挂起后的完成** · 前置：FL01、FH06 · 文件：`tests/tokens.cpp`。
  - **问题**：只测空批且直接置布尔值，不能发现错误分支、快路径、正常路径全派给同一 executor。
  - **证据**：[VFY06](../../reviews/2026-12-17-flash-review.md#vfy06)，`run_t10:547–590`。
  - **修法**：每组使用独立上下文，I/O 和普通关联 executor 在 `io`，显式 immediate 在 `other`。分别测试空批、非零 flags、预排队、空队列先挂起后投包；前 3 种各加默认非重入对照。记录 `io/other.get_executor().running_in_this_thread()` 和发起栈标记。预排队用非消费检查确认包可读；挂起场景必须在发起返回之后才投包。
  - **验证**：跑 T10、U01–U04。显式模式用单线程交替有界 `poll_one` 驱动两个 context，已 stopped 时先 restart；不要先在持有待处理 work 的错误 context 阻塞 `run()`。判定实际回调所在 context，不只看驱动顺序。
  - **预期**：默认发起不重入；前三类显式 immediate 在 `other` 分别得到 `({},0)`、`(invalid_argument,0)`、`({},1)`；真正挂起后成功在普通关联 executor 得 `({},1)`，全部只回调一次。
  - [ ] `FL05-R2` <a id="fl05-r2"></a>**T10 · 只补公共 API 执行位置证据** · 前置：S53 · 双端 · 仅 `tests/tokens.cpp::run_t10`。
    - **问题与证据**：`:1200–1419` 已采集两 context 与发起栈状态，`W/full:129` 没有各场景实值；`L/R05` 的 Service 输出不能代替公共 API。
    - **修法**：在每组发起返回后保存 calls，驱动后统一输出场景、默认/显式、前后 calls、ec/n 和 `in_initiate_stack/in_io/in_other`。原有返回分支打印具体期望，不能再次调用 handler 取样。
    - **验证与预期**：跑 T10、U01–U04。四类各两组，发起时 0、结束 1；默认均在 io，显式前三类在 other、挂起后在 io。不得用先驱动哪个 context 推断回调位置。
  - **[R2-53](09-fx06-r3.md#r2-53) · FL05-R2 PASS**：`W:544–551`、`L:536–543` 八组发起栈均未回调，最终 1 次；显式立即组在 other，真正挂起后在 io。T09 追补不碰此组。

<a id="fl06"></a>
- [ ] `FL06` **I05：直接覆盖 IOCP Service 的显式 immediate 分支** · 前置：FL05 · 平台：Windows · 文件：`tests/iocp_ops.cpp`。
  - **问题**：I05 名称中有定制 immediate，实际未给 `deliver_ready` 传相应 handler。
  - **证据**：[VFY06](../../reviews/2026-12-17-flash-review.md#vfy06)，`run_i05:359–415` 仅有默认投递与未运行销毁。
  - **修法**：仿 I05 分配真实 `recv_op<decltype(bound), executor_type>`，`bound=bind_immediate_executor(other.get_executor(),handler)`。显式 `set_ready({{},0})` 配空结果，使用稳定的 I/O executor 局部变量，经 `release_op` 后交 `svc.deliver_ready`；不得直接调 `do_immediate` 或再次解引用 op。完成记录实际运行位置和 ec/n。
  - **验证**：跑 I05、I07、T10。两个 context 均未运行时发起，先核对 0 次，再按 FL05 有界驱动；保留默认非重入和销毁无回调两项对照。
  - **预期**：只有显式分支在 `other` 完成一次 `({},0)`；若错误走默认投递，此用例应因执行位置不符而失败。不得引入 `select_reactor`。
