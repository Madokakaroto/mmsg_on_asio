# FI · 公共接口与后端错误语义

[执行入口、命令和回报模板](README.md) · [D/P/W 合同](../execution/02-batch.md) · [G 的重载规则](../execution/07-algorithms.md)。本组是生产修复。优先把触发错误的最小调用加入已有测试，**必须实例化函数体**；单用 `requires` 证明候选存在不能替代正例。负例放在依赖模板的 `requires` 内，避免普通函数中直接写非法表达式导致整个测试编译失败。

<a id="fi01"></a>
- [ ] `FI01` **G13：消除四个带 flags 的短重载二义性** · 前置：FB01 · 文件：`inc/sendmmsg.hpp`、`inc/recvmmsg.hpp`、`tests/algorithms.cpp`。
  - **问题**：当第四个参数是完成条件且省略 token 时，`(v,r,f,token)` 与 `(v,r,f,cond,默认 token)` 都可行。
  - **证据**：[P1-01](../../reviews/2026-12-17-flash-review.md#p1-01)。两个头第 117、251 行只有 `flag_arg<F> && token_arg<Token>`，与第 104、238 行无 flags 版本不同。
  - **修法**：先为 `async_sendmmsg_to/async_recvmmsg_from/async_sendmmsg/async_recvmmsg` 分别用对应的可写左值描述符数组构造 `auto op=asio::名字(v,msgs,0,asio::transfer_exactly(1));`。只对四个 `(flags,Token&&)` 短重载补 `(!mmsg_detail::condition_arg<Token>)`，保持完整重载、默认 token、转发和返回值不变。去掉 G13 中的逗号 `false`，核对回调的 ec、次数和条数。
  - **验证**：构建 `mmsg_algorithms`，修复前记录四个 ambiguous 的候选位置。修复后每个方向覆盖 `(0,cond)`、`(cond)`、`(0,callback)`、`(0,cond,asio::deferred)`，至少一对收发真正启动默认结果，给 2 槽只传第 1 条。保留 `asio::`、`asio::mmsg::`、ADL；加错误方向、裸 socket、临时 vector 的编译负例。跑 G10–G13。
  - **预期**：四方向均唯一匹配；无显式 token 的默认 view 得到可启动的惰性操作，条件只推进 1，尾槽不变。不能通过删短式、强制用户传 token 或把条件当 handler 消除诊断。
  - [ ] `FI01-R2A` <a id="fi01-r2a"></a>**P2 · G13：使忽略条件必然可见** · 前置：S53 · 双端 · 仅 `tests/algorithms.cpp::run_g13`，原生产权限不适用。
    - **问题与证据**：`:1174–1194` 连接组只有一槽，`transfer_all()` 与 `transfer_exactly(1)` 结果相同。`:1132–1161` 非连接组收发共用一包，若接收忽略条件，可能只表现为挂起。`W/full:157,159` 不能区分两者。
    - **修法**：四方向各用独立 socket 对、两份不同的非空 payload 和两槽左值数组，尾槽预置非零长度哨兵。真实启动 `(v,msgs,0,transfer_exactly(1))` 的默认结果。发组用原生对端验证只收到首包，再读 `would_block`；收组预投两包，原语组合只收首包，原生再读必须为第二包。连接组先互连；原生复查用非阻塞和有限期限。不要把发组只发一包的队列当成收组的输入。
    - **验证与预期**：跑 G10–G13 和 G13.versioned。每方向输出模式、调用次数、ec/n、首尾长度、尾哨兵、原生复查内容/错误；最终回调一次 `(ok,1)`。同一结果判断对 n=2、尾已写、第二包错误的记录均拒绝。保留所有原编译负例。
  - [ ] `FI01-R2B` <a id="fi01-r2b"></a>**G13：补齐四方向尾参数矩阵** · 前置：FI01-R2A · 双端 · 仅 `tests/algorithms.cpp` 的 G13。
    - **问题与证据**：`:1198–1230` 其他三种调用形态只对 `async_sendmmsg_to` 实例化。仅编译一个方向或用 `requires` 不能证明其余函数体正确。
    - **修法**：复用上卡独立场景，分别对 `async_sendmmsg_to/async_recvmmsg_from/async_sendmmsg/async_recvmmsg` 补 `(cond)`、`(0,callback)`、`(0,cond,asio::deferred)`。`cond=transfer_exactly(1)`；无条件回调组准备恰好两条并按默认 transfer_all 验 2。每个惰性结果只启动一次，保留限定名、ADL、错误方向、裸 socket、临时 vector 的原检查。
    - **验证与预期**：跑 G10–G13、G13.versioned。每个 G13 进程能定位 4 方向 × 4 种形式，带条件 1、无条件 2，均成功一次且数据正确。默认与版本化 target 分别编译，Android 由 FX05-R2 复编，不改生产重载。
  - **[R2-53 复审](09-fx06-r3.md#r2-53) · FI01-R2A/B 核心 PASS，退回观测与前置检查**：`W:684–699,707–722`、`L:676–691,699–714` 两个程序各有 16 组，12 组带条件收发 1 条、4 组无条件收发 2 条。保留现有调用和错结果对照；以下两卡分别负责预投、复查，不重写矩阵。
  - [ ] `FI01-R3A` <a id="fi01-r3a"></a>**P2 · G13 逐包确认两次预投** · 前置：R2-53 · 双端 · 仅 `tests/algorithms.cpp` 的 `g13_run_recv_from`、`g13_run_recv` 与本地判定。
    - **问题与证据**：`:1522–1529` 两次 `b.send` 共用 `send_ec`，只检查第二次，第一包失败可被覆盖；`:1432–1433` 也未检查两次 `send_to` 的字节数。真实成功日志不能排除此分支。少一包会破坏“恰收一条后仍有第二包”的前置，甚至使无条件组等待。
    - **修法**：每次用 ec 重载，保存实际字节数与 ec，先验 `!ec && bytes==payload.size()` 再进行下一步。任一失败打印方向、调用形态、包号、预期 2、实际长度和 ec，设 `rc` 非零并返回 false；不得发起组合读、补发或靠超时判失败。保留连接与非连接两条路径。
    - **验证与预期**：用同一预投判断分别喂首包错误、次包短发、两包正常；前两者指向包 1/2，正常两包各 `(ok,2)`。跑 G10–G13、G13.versioned，两个接收方向的每种形式都要能定位 `a1`、`b2` 预投结果，原回调次数与条数不变。
  - **[R3b](10-fx06-r4.md#r3b) · FI01-R3A 逐包判定通过，仅退回正式成功记录**：`tests/algorithms.cpp:1541–1557,1646–1660` 已按包保存并立即检查 `ec1/n1`、`ec2/n2`。`W:706–712` 是自检；`W:714–729,745–760`、`L:694–709,725–740` 是组合操作结束及复读值，不是两次原生预投的返回值。
  - [ ] `FI01-R4A` <a id="fi01-r4a"></a>**P2 · G13 为正式接收组逐包记录预投实值** · 前置：[R3b](10-fx06-r4.md#r3b) · 双端 · 仅 `tests/algorithms.cpp` 的 `g13_presend_ok` 及 `g13_run_recv_from`、`g13_run_recv` 的四个现有预投检查点。
    - **问题与证据**：`:1262–1289` 只在 `!c.ok` 打印。`both-normal` 是人工输入，即使它通过，也不能回答 `recv (cond)` 发起前实际发了几字节。不能用最终 `n`、槽长或读回的 `b2` 倒填。
    - **修法**：每次 `send_to`/`send` 返回后仍只构造一次 `g13_presend_check`，用该记录输出一次 `G13 [方向 形态] presend packet=… payload=… expected_bytes=… actual_bytes=… ec=… ok=…`，成功也输出。payload 取该次 `p1/p2` 的两个字符，按已知数组长度打印，不把返回长度当可读范围。自检输出用独立标签，不计作正式预投。保持 `g13_check_presend` 判据和短路：首包失败不发次包，任一失败不发起组合读，`rc` 非零；不为打日志补发、补读或改重载。
    - **验证**：双端按[单卡命令](10-fx06-r4.md#capture)跑 `^mmsg[.](G10|G11|G12|G13|G13[.]versioned)$`，应有 5 项。对两个 G13 进程分别按 `方向 + 形态` 分组，核对每组顺序、唯一性和原始行号；保留首包错误、次包短发、正常两包 4 个自检结果。
    - **预期**：每进程 `recv_from/recv × (0,cond)/(cond)/(0,callback)/(0,cond,deferred)` 共 8 组，恰 16 条正式预投，均先 `1/a1` 后 `2/b2`，各 `expected_bytes=actual_bytes=2 ec=ok ok=1`，先于对应最终结果。另有原 16 组完成记录，条数分布和下卡复读判据不变。Android 只复编。
  - **[R4-53](11-fx06-r5.md#r4-53) · FI01-R4A PASS**：`tests/algorithms.cpp:1264–1304,1561–1575,1667–1680,1922–1937,1988` 按实际发送结果逐包判断和打印，失败短路。`W:724–755,773–804`、`L:704–735,753–784` 每进程 8 对正式预投均先 `a1` 后 `b2`，各 `(ok,2)`，另有 16 组完成，12 组 1 条、4 组 2 条。`W:722,771`、`L:702,751` 的 4/4 是自检。旧索引遗漏发送组交 [FE03-R5](12-evidence.md#fe03-r5)，不改 G13。
  - [ ] `FI01-R3B` <a id="fi01-r3b"></a>**P2 · G13 区分没读与读失败** · 前置：[FI01-R3A](#fi01-r3a) · 双端 · 仅 `tests/algorithms.cpp` 的 G13 对端复查、判定和输出。
    - **问题与证据**：`:1481–1505,1574–1597` 用 `invalid_argument` 初始化 `probe_ec`，无条件接收实际没复读却判断该值并打印为错误。`W:694–695,717–718` 显示成功 `n=2` 同时 `second=(asio.system:10022,0,)`；`:1329–1342,1404–1417` 发送组首读失败时也不能把跳过的次读报成实测。
    - **修法**：用 `attempted` 或可选记录表示是否执行，调用处才置位；未调用只输出 `second=NOT-RUN`，不比较初始化 ec。无条件接收要求未复读且两槽内容正确；带条件接收必须真读到 `b2`，非连接还验来源。发组首读失败直接失败；首读成功后的次读必须真执行，带条件为 `would_block`，无条件为 `b2`。不为打印多读一次。
    - **验证与预期**：正式判定拒绝“需要读却未读”“实际读到 invalid_argument”“第二包错误”，接受无条件接收未读。跑 G10–G13、G13.versioned；每个 G13 进程正常 16 组中只有 `recv_from/recv (0,callback)` 两行 `second=NOT-RUN`，12/4 条数分布不变。Android 只编译交 FX05-R3。
  - **[R3b](10-fx06-r4.md#r3b) · FI01-R3B PASS**：`W:713–729,744–760`、`L:693–709,724–740` 复读对照和正式矩阵已核。每进程 12 组带条件 `n=1`、4 组无条件 `n=2`；仅两个无条件接收组 `second=NOT-RUN`，带条件接收均真读到 `b2`。保留判据，不因上卡补日志重写复读。

<a id="fi02"></a>
- [ ] `FI02` **D08/D10：统一两遍遍历的 Asio buffer 转换** · 前置：FB01 · 文件：`detail/mmsg_ops.hpp`、`tests/batch_layout.cpp`、`tests/connected.cpp`。
  - **问题**：分段元素只需能隐式转成目标 buffer；当前代码直接读代理成员，第一次计量和第二次填表都会失败。
  - **证据**：[P1-02](../../reviews/2026-12-17-flash-review.md#p1-02)，`measure:60–64`、`fill_buffers:140–155`；对照 `A/detail/is_buffer_sequence.hpp` 的可转换性判断。
  - **修法**：测试定义 `const_proxy` 和 `mutable_proxy`，分别只保存一个 buffer 并提供对应的 `operator asio::const_buffer() const noexcept` 或 `operator asio::mutable_buffer() const noexcept`，不提供 `data/size`。`std::array<proxy,2>` 先过 Asio trait，再进实际 `prepare_batch`。在两个循环都用 `std::conditional_t<is_receive_v<K>,asio::mutable_buffer,asio::const_buffer>` 的局部值从 `*it` 隐式初始化，再取长度和地址。保留溢出校验、段次序、空序列和原生 ABI 边界的 const 处理。
  - **验证**：先记录缺成员的编译失败。D08 断言两段长度 2+3、总容量 5；D10 比较 native 指针和长度，读写不同存储。C07 追加一条代理发送和可写代理接收的真实 loopback。跑 D02、D08–D10、C06–C08；只读 proxy 作接收仍须编译期拒绝。
  - **预期**：两端后端均可实例化，实际收发返回 1 条、5 字节、内容和分段准确；96 段、空负载和 SBO 对照不退化。禁止通过收窄 traits 或为测试代理补成员绕过。
  - [ ] `FI02-R2A` <a id="fi02-r2a"></a>**D08/D10 · 输出第 65 段与代理布局** · 前置：S53 · 双端 · 仅 `tests/batch_layout.cpp`。
    - **问题与证据**：`:479–487,543–579,665–715` 已有两次遍历的实质检查；`W/full:27,31` 没有结果值。补日志，不改 `measure/prepare_batch`。
    - **修法**：D08 输出实际 segments/capacity。D10 保存真实段数、堆标记、逐段核对数；第 65 段是下标 64，即 `list.first(21)[1]`，按平台取 WSABUF 或 iovec，先验范围，打印地址是否命中和长度。代理组分别输出读写两段各自的地址比较、长度和 limit；绝不打印或解引用越界元素。
    - **验证与预期**：跑 D02、D08–D10。96 段全部检查，`#65` 地址等于 `storage.data()+64`、长度 2；代理 2 段、容量 5，收发原生长度 `[2,3]` 且各指向本组正确存储。失败打印实际段下标与期望，不能只印 `96 OK`。
  - [ ] `FI02-R2B` <a id="fi02-r2b"></a>**C07 · 输出真实 96 段收发与只转换代理** · 前置：S53 · 双端 · 仅 `tests/connected.cpp::run_c07`。
    - **问题与证据**：`:570–609,665–689` 有逐槽断言，`W/full:99` 无运行实值；只编译代理不能证明数据通过两次转换。
    - **修法**：缓存现有收发返回值，不重复发包取值。分别打印 32×3 组的收发条数、逐槽比较数、首错位置，以及代理组的 ec、条数、收发写回长度和实际前 5 字节。保留只读代理不得接收的编译负例。
    - **验证与预期**：跑 C06–C08、D08、D10。真实 32 条各 6 字节且内容逐槽相等；代理各 1 条、5 字节、`ABCDE`。失败可区分发送、接收、长度与内容错误，不在错误时按不可信长度读取缓冲。
  - **[R2-53 复审](09-fx06-r3.md#r2-53) · FI02-R2A/B 退回**：`W:100–102,117–119,405–406` 与 `L:100–102,117–119,397–398` 有真实分段及代理结果。第 65 段、代理转换和实际回环保留；Windows 同时出现 3 条 C4477。只修测试，不沿用 FI02 的生产修改权限。
  - [ ] `FI02-R3A` <a id="fi02-r3a"></a>**P1 · 消除 D10 的变参错误，先验范围再查 D08/D10 布局** · 前置：[R2-53](09-fx06-r3.md#r2-53) · 双端 · 仅 `tests/batch_layout.cpp`。
    - **问题与证据**：`:665–677` 把 32 位 Windows `long` 传给 `%zd`；`W/build.log:44` 和 `W/release-build.log:44` 均报 C4477，`W:117` 的 `first_bad=4294967295` 对比 `L:117` 的 `-1`。`:500–507,613–619` 最后一个 buffer 从索引 95 起长度 3，96 字节存储不足。`:513–540,634–659,776–786,813–824` 在完整验证布局前访问元素；`small_mmsg_list.hpp:84–88` 的 `first()` 只做指针加法。这是静态边界风险，不表示已观测到越界读取。
    - **修法 1**：保留下标与 96 段，底层存储至少 98 字节。保留 `size_t` 索引，先分辨无错误哨兵，再将 `-1` 或已验证索引保存为 `std::ptrdiff_t` 用 `%td` 输出；不要把 `size_t(-1)` 直接强转。错段打印首错下标、实际地址与长度，期望长度为 `index%3+1`，不是一律 2。
    - **修法 2**：提取本 TU 只读范围检查。先验 `step.ec/limit`、`i<layout.size()`，再取布局，验预期 offset、segments、`offset<=buffers.size()`、`segments<=buffers.size()-offset` 和 `j<segments`，之后才能 `first(i)[j]`，诊断也遵守该顺序。96 段组每槽 `(3*i,3)`；代理组 `(0,2)`。失败只报已安全取到的字段，返回非零。
    - **验证与预期**：用纯值样本验证少一槽、偏移越界、剩余不足及合法 `(63,3)`；不得构造越界指针。新编 Windows Debug/Release 的 `mmsg_batch_layout`，本文件无 C4477；双端跑 D02、D08–D10。`checked=96 first_bad=-1`，下标 64 地址为 `storage+64`、长度 2；代理容量 5、两段 `[2,3]`。另一文件的两条警告由 R3B 负责。
  - **[R3b](10-fx06-r4.md#r3b) · FI02-R3A 部分通过，仅退回 D10 两个接收分支**：`W:100–103,118–127`、`L:100–103,118–127`、`W/release-fixed.log:34–36` 已有范围自检 6/6、`checked=96 first_bad=-1 #65=addr_ok=1 len=2` 和代理 `[2,3]`。98 字节存储、`%td`、96 段和代理路径保留；未实测到越界。
  - [ ] `FI02-R4A` <a id="fi02-r4a"></a>**P2 · D10 在普通接收和空序列取首段前验证布局** · 前置：[R3b](10-fx06-r4.md#r3b) · 双端 · 仅 `tests/batch_layout.cpp::run_d10` 对应两组及本 TU 范围自检。
    - **问题与证据（静态）**：`:939–979` 普通组只验 `step.ec/limit`，空序列多验 `buffers.size()==1`，均直接 `list.first(0)[0]`。`include/mmsg/detail/small_mmsg_list.hpp:84–88` 不检查 layout 或偏移；即使容量为 1 也不能推出唯一槽的 offset 正确。空序列按 `detail/mmsg_ops.hpp:85–88` 计一个占位段，不是零段。
    - **修法**：给两组不同名称，如 `recv-single`、`recv-empty`。先验 `!step.ec && step.limit==1`、原生数组恰 1 项，调用现有 `validate_slot_from_list(step.ec, step.limit, name, list, 0, 0, 1, true, 0, &q)`；参数依次为槽 0、期望偏移 0、期望段数 1、检查段下标 0。返回非空立即打印原因和已安全读取的值，非零退出。只在通过后取 `list.first(0)[0]` 一次，两端用已有 native helper 取地址和长度。普通组验 `storage.data()`、4；空组只验占位长度 0，不解引用占位地址。两组成功也输出实际布局、长度及适用的地址比较结果，失败路径不能为了诊断先形成指针。
    - **验证**：用 `validate_slot_range` 纯值对照：`limit=layout_size=buffers_size=1`、`offset=0 segments=1 j=0` 合法；各只改一项为缺 layout、offset 1、segments 0、buffers_size 0、j 1 分别拒绝，期望值保持不动。不制造坏指针；静态核对两个 `first` 及错误打印均在检查之后。
    - **预期**：双端跑 `^mmsg[.](D02|D08|D09|D10)$` 共 4 项，Windows Release 另跑 D08/D10/C07。两条正式记录均为 `(limit,offset,segments)=(1,0,1)`，普通 `addr_ok=1 len=4`，空 `len=0`。旧 6 个样本、96 段、代理、无 C4477 不退化；任一自检或正式判断与期望不符须非零退出。
  - **[R4-53](11-fx06-r5.md#r4-53) · FI02-R4A 边界保护通过，退回精确数量与前置诊断**：`W:118–135`、`L:118–135` 范围自检 12/12，正式 `recv-single`、`recv-empty` 均为 `(1,0,1)`，长度 4/0；`W/release-fixed.log:41–42` 一致。两组均已先验范围再取指针。以下是判据缺口，不是实测越界或多分配。
  - [ ] `FI02-R5A` <a id="fi02-r5a"></a>**P2 · D10 两个接收组必须恰有一个原生 buffer** · 前置：[R4-53](11-fx06-r5.md#r4-53) · 双端 · 仅 `tests/batch_layout.cpp` 的 `run_d10`、本 TU 单槽前置判断与自检。
    - **问题与证据**：`:969–981` 普通组没有检查 `list.buffers.size()==1`；`:84–92` 的通用范围判断允许剩余容量大于段数，`offset=0 segments=1 buffers_size=2` 会通过。`:969–970,1001–1004` 预处理失败、limit 不对或空组数量不对只返回数字，日志无法定位。不得把通用范围判断改成全局相等，多槽组还要用它。
    - **修法**：新增纯值 `d10_recv_preflight(ec, limit, buffers_size)`，按顺序返回 `prepare-error / wrong-limit / wrong-buffer-count / ok`，只接受 `!ec && limit==1 && buffers_size==1`。两处 `prepare_batch` 返回后先缓存实值并调它；失败打印组名、原因、期望 `ec=ok limit=1 buffers_size=1`、实际 ec 类别/值和两个数量，立即非零退出。通过后仍须 `validate_slot_from_list(...,0,0,1,true,0,&q)` 成功才取 `first(0)[0]`。保留地址与长度检查，两个成功行都追加实际 `buffers_size`，不读取空占位指向的内容。
    - **自检**：在 `run_d10` 原 12 例之外，用同一前置函数验 5 个独立样本：`(ok,1,1)` 接受；只改 ec 为 `invalid_argument`、limit 为 2、数量为 0、数量为 2，分别命中指定原因。先说明为什么 2 能通过旧范围检查，不能把“多一项”与“偏移错”混成一个坏样本。逐项打印名称、输入、期望、实际和判定，错因不符也非零。只传数值，不构造错误指针。
    - **验证与预期**：按[单卡约定](11-fx06-r5.md#capture)双端 Debug `^mmsg[.](D02|D08|D09|D10)$` 4 项，Windows Release `^mmsg[.](D08|D10|C07)$` 3 项。核对旧 12 例与新 5 例、两组均 `buffers_size=1`、普通 `addr_ok=1 len=4`、空 `len=0`。96 段、代理、首错 −1 和无 C4477 保留。新行格式交 [FE04-R5](12-evidence.md#fe04-r5)。
  - **[R5-53](13-fx06-r6.md#r5-53) · FI02-R5A PASS，不再派修**：`tests/batch_layout.cpp:137–145,824–866,1023–1062,1071–1107` 两组均先验 `ec/limit/buffers_size`、再验布局、最后取首段。`W:118–140`、`L:118–140` 旧 12 + 新 5 共 17/17，数量 0、2 均因 `wrong-buffer-count` 被拒，正式两组均恰 1 项、长度 4/0；`W/Release/release-fixed.log:39–47,67` 复验通过。日志中实值与期望同名造成的误判仅退 [FE04-R6](12-evidence.md#fe04-r6)，不改 C++ 或输出格式。
  - [ ] `FI02-R3B` <a id="fi02-r3b"></a>**P1 · C07 收发首错索引的类型匹配** · 前置：R2-53，独立于 R3A · 双端 · 仅 `tests/connected.cpp::run_c07`。
    - **问题与证据**：`:640–648` 两个 `%zd` 都传 `long`。`W/build.log:66,70`、`W/release-build.log:66,70` 均报 C4477；`W:405` 两个首错位均为 `4294967295`，`L:397` 均为 `-1`。实际收发成功不能消除变参类型不匹配。
    - **修法**：对 `tx_bad`、`rx_bad` 各自判断哨兵，转成有明确类型的 `std::ptrdiff_t` 后分别用 `%td`；实际无符号条数仍用 `%zu`。保留首错提前失败和逐槽校验，不将索引写死为 `-1`，不改发包数。
    - **验证与预期**：Windows Debug/Release 重新编译 `mmsg_connected` 均无本文件 C4477；双端跑 C06–C08、D08、D10。C07 两侧 `checked=32`、`tx_bad=-1 rx_bad=-1`、每槽 6 字节，代理收发各 1 条 5 字节 `ABCDE`。用局部索引样本核对 0、31、无错分别保留 0、31、−1，不对真实数据做变异。
  - **[R3b](10-fx06-r4.md#r3b) · FI02-R3B PASS**：`W:425–427`、`L:405–407`、`W/release-fixed.log:44–46` 索引 `0/31/−1`，收发各检查 32 条、各 6 字节，两个首错均 `-1`，代理各 1 条 5 字节 `ABCDE`。Windows 首构建 Debug/Release 无 C4477；`connected.cpp` 不再派修。

<a id="fi03"></a>
- [ ] `FI03` **G13：保证版本化和默认 Asio 共用唯一公共 mmsg 空间** · 前置：FI01 · 文件：`inc/{sendmmsg,recvmmsg}.hpp`、`detail/composed.hpp`、`tests/CMakeLists.txt`。
  - **问题**：导出别名和描述符位于两个 `mmsg`，开启版本宏后公共伞头无法编译。
  - **证据**：[P2-02](../../reviews/2026-12-17-flash-review.md#p2-02)，`sendmmsg.hpp:289–299`、`recvmmsg.hpp` 同构尾部，`A/detail/config.hpp:1651–1695`。
  - **修法**：在测试内另建 `mmsg_algorithms_versioned`，复用 `algorithms.cpp`，仅该目标 PRIVATE 定义 `ASIO_ENABLE_VERSION_NAMESPACE`、链接 `mmsg::mmsg`，注册 `mmsg.G13.versioned` 参数 G13 和超时。算法函数仍在 `namespace asio { ASIO_INLINE_NAMESPACE_BEGIN ... }`；先闭合 inline namespace 和 asio，再在外层 `namespace asio::mmsg` 放四条 `using ::asio::...`。`associator` 特化放到与原生主模板相同的 inline namespace，引用原有 `::asio::mmsg::detail::batch_op`。不移动现有类型，不新增第二份算法。
  - **验证**：先记录新目标的 `mmsg is ambiguous`；修后构建两个目标，跑 `^mmsg[.]G13([.]versioned)?$`，应匹配 2 项，再跑 G08、G14。两个编译配置不能在同一可执行文件中混用宏。
  - **预期**：两模式公共伞头、两种限定名、ADL 均可用，FI01 的默认 token 调用不退化。消费者默认编译参数未被修改。

<a id="fi04"></a>
- [ ] `FI04` **W01：补非重叠 Winsock 错误映射** · 前置：FI02 · 平台：Windows · 文件：`detail/mmsg_ops.hpp`、`tests/winsock_batch.cpp`。
  - **问题**：快路径直接返回系统错误 64，调用方无法统一判断连接重置。
  - **证据**：[P2-03W](../../reviews/2026-12-17-flash-review.md#p2-03w)，`win_error` 与 `A/detail/impl/socket_ops.ipp:1099–1102` 不一致。
  - **修法**：先向 `run_w01` 加 `win_error(ERROR_NETNAME_DELETED)` 和 `decode_recv` 的同码输入，普通错误保留 bytes/flags 哨兵。仅在非重叠 `win_error` 用符号常量映射 `asio::error::connection_reset`。不要改 Slot-0 的 `complete_iocp_*`、weak token 或截断处理。
  - **验证**：确认旧返回不等于预期；跑 W01–W04、I02、I03、I09。对照端口不可达、would_block、无关错误、两种截断。比较完整 `error_code`，不只比 `value()`。
  - **预期**：新输入精确为 `connection_reset`；端口不可达仍为 `connection_refused`，无关错误仍在 system category，IOCP 取消仍为 `operation_aborted`。

<a id="fi05"></a>
- [ ] `FI05` **P02：区分返回 0 条和成功收到零字节包** · 前置：FI02 · 平台：Linux epoll，Android 复编 · 文件：`detail/mmsg_ops.hpp`、`detail/impl/mmsg_ops.ipp`、`tests/posix_batch.cpp`。
  - **问题**：非空原生调用返回 0 条时，`ret>=0` 误报成功，可能使上层提前停止。
  - **证据**：[P2-03L](../../reviews/2026-12-17-flash-review.md#p2-03l)，`posix_batch:13–31`，原分册 02 的 P 组明确约定异常零进度。
  - **修法**：在 reactive 分支提取 `inline outcome posix_nonnegative(int ret, unsigned requested) noexcept`，前提 `ret>=0`。先按原行为提取并在 `posix_batch` 非负分支调用，再写输入 `(0,1)` 的 RED；修为 `ret==0 && requested>0` 返回 `{asio::error::would_block,0}`，其余按条数成功。负数路径先存 errno，维持 EINTR 重试和其他映射；不得使用全局 syscall 替身或读取旧 errno。
  - **验证**：P02 直接调用生产 helper，对照 `(0,0)`、`(1,1)`、`(2,2)`；保留真实空读、双包及坏 fd。跑 P02–P04、R01、C05、C06、G12。分离模式也要链接。记录 0 条是受控输入，不声称内核自然返回过 0。
  - **预期**：仅非空请求零条得到 `would_block,0`；空批成功 0，成功收到零字节包仍为 `({},1)`；不改用逐包调用。
