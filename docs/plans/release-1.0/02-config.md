# G02 · 与 standalone Asio 共用编译配置

[主计划](../release-1.0.md#dispatch) · [测法](../release-1.0.md#commands)。本组沿用 Asio 1.38.2 的 `src/doc/using.qbk`、`include/asio/{impl/src.hpp,ssl/impl/src.hpp,detail/config.hpp,detail/throw_exception.hpp,detail/memory.hpp}`。目标是与宿主共建，不在库接口上强制一种模式。不得改第三方、关闭现有负例或新建独立 mmsg DLL 宏。

**模式命名**：`H` 默认头文件；`S` 各 TU 一致定义 `ASIO_SEPARATE_COMPILATION`；`D` 各 TU 一致定义 `ASIO_DYN_LINK`，由共享库提供实现。`eh` 为正常异常，`noeh` 为 `ASIO_NO_EXCEPTIONS` 加关闭编译器异常。每个可执行文件只用一种模式。新目标全部在 `tests/modes/`，只在原生顶层测试中用 `add_subdirectory(modes)` 注册，测试名 `mmsg.mode.<H|S|D>.<eh|noeh>`，标签 `modes`，各 15 秒。不要改变旧四组消费者的测试数。

<a id="cfg01"></a>
### [ ] CFG01 · 原子迁移实现入口和所有现有使用者

- **前置 / 证据**：API06。`include/mmsg/impl/src.hpp` 先包含 config，后借 `<asio/impl/src.hpp>` 定义 `ASIO_SOURCE`。MSVC 动态链接时导入导出已定；另一个宿主 TU 若已编 Asio 会产生重复定义。
- **改动**：仿照 `asio/ssl/impl/src.hpp`，在首次包含 Asio 配置之前按上游约定定义 `ASIO_SOURCE`，保留 header-only 拒绝诊断，移除代编 `<asio/impl/src.hpp>`，仅包含本库必要声明与自身 `.ipp`。宏不经 INTERFACE 或公共伞头传播。独立实现 TU 的这类入口必须在普通 Asio 头 / 预编译头之前。不要手改 `ASIO_DECL`。
- **同步迁移**：`tests/separate_smoke.cpp`、`tests/consumer/src.cpp`、`tests/compile_fail/duplicate_src.cpp` 的合并提供者均按 `<asio/impl/src.hpp>` → `<mmsg/impl/src.hpp>`，各一次。核对使用点并同步根 README 分离编译短说明。重复负例故意生成两个完整提供者；Windows 诊断允许是 Asio 符号。`header_only_src.cpp` 仍只含 mmsg 入口。
- **验证 / 预期**：测 `G14, G14.reject_header_only_src, X04.reject_missing_src, X04.reject_duplicate_src`，跑矩阵。依次要求真实回环、指定编译错误、未解析符号与同对象正对照通过、两个实现都先编译成功再重复符号失败。保留 `fx01_match_link` 与 16 项矩阵自检，不靠任意失败通过。

<a id="cfg02"></a>
### [ ] CFG02 · 宿主与扩展分开编译正例

- **前置 / 证据**：CFG01。G14 单 TU 和 `consumer_separate` 合并实现无法发现扩展再次包含 Asio 本体。`detail/impl/mmsg_ops.ipp::posix_batch` 是当前唯一 mmsg 非模板外联实现；Windows 没有该符号。
- **改动**：新增 `tests/modes/CMakeLists.txt`、`asio_source.cpp`（只含 Asio 实现入口）、`mmsg_source.cpp`（只含 mmsg 实现入口）。用两个 OBJECT 目标的对象直接链接到 `mmsg_mode_split`，业务 TU 复用 `tests/consumer/main.cpp`、两份 `*instantiations.cpp`；三类目标分别链接 `mmsg::mmsg`、统一 S 宏，不通过静态库按需抽取隐藏重复。注册 `mmsg.mode.split`，与六格分计。勿把 `ASIO_SOURCE` 定义给使用者。
- **验证 / 预期**：测 `mode.split, G14, X04.reject_duplicate_src`；看 verbose 编译行确实有两份不同对象，运行 `consumer ok`。Linux 另用 `nm -C` 核对扩展对象定义 `posix_batch`、Asio 对象不定义它；Windows 只验分离与完整消费，不能要求缺 mmsg 对象必定链接失败。

<a id="cfg03"></a>
### [ ] CFG03 · 让批次内部数组可显式报告分配失败

- **前置 / 证据**：CFG02。`small_mmsg_list.hpp::small_array::reset` 当前 `make_unique<T[]>`；`mmsg_ops.hpp::prepare_batch` 捕获所有异常并误作 `no_memory`。禁止只删 catch 让失败走空指针。
- **改动**：`small_array::reset(n)` 返回 bool；内联释放旧堆并成功，溢出用临时 `unique_ptr<T[]>` 接 `new(std::nothrow) T[n]()`，保留值初始化与尺寸上溢检查，失败不发布新指针/新尺寸。只用于项目现有元素，先核对构造行为，不假设 nothrow new 可吞构造异常。`small_mmsg_list::{reset_slots,reset_buffers}`、`batch_result::reset` 逐层返回失败；后者仅成功后清理有效槽。
- **联动**：同卡在 `layout_prefix`、`prepare_batch` 每个分配点立刻检查，失败 `{asio::error::no_memory,0}`，不继续填数组、不发起报文收发、不提交前缀。累加溢出时若已有有效前缀，先按该前缀分配 buffers 再返回；不得提前返回未分配 buffers 的非空前缀。`arm_slot0` 固定重置 1 个内联槽，不增加新分配。保留正常异常模式下原有保护直到 CFG05；检查所有直接调用者，测试中分配失败应显式失败。
- **验证 / 预期**：测 `D05, D06, D07, D09, D10, C07, C08, C09, FM01, FM02, FM03`，Windows 加 `I01, I06, I07`，Linux 加 `P01, P04`。32/33/32 和 64/65 阈值、零长度、最后一段、前缀、分配器计数不退化。

<a id="cfg04"></a>
### [ ] CFG04 · 可重复的内部内存不足负例

- **前置 / 证据**：CFG03。正常 33 项只证明堆回退，不能证明失败安全。不得耗尽机器内存，不在生产头挂全局开关。
- **改动**：新增独立 `tests/modes/allocation_failure.cpp`，仅本进程替换匹配的非抛出数组分配入口，未开启时遵循正常分配/释放配对，窗口内按第 k 次目标数组申请返回空；用 RAII 复位并核实实际命中。与全局 `allocation_probe.cpp` 分离。若工具链会消除分配，使用可观察的窄分配策略模板测试同一 `reset` 逻辑，须证明失败点命中，不能按打印数字判定。
- **验证 / 预期**：注册测 `mode.oom`。在预先建好的 socket、33 条 × 3 段上分开击中 layout、仅 POSIX 的 headers、buffers、results；每次真实同步调用 `(no_memory,0)`、描述符不动、对端读空，无失败时同路径恢复成功。异步至少命中一次、完成恰 1 次、无元数据提交。再测 `FM03, T11`，原探针保持独立。

<a id="cfg05"></a>
### [ ] CFG05 · 两后端的异常与回滚边界

- **前置 / 证据**：CFG04。`prepare_batch` 及 `detail/{reactive,win_iocp}/impl/*service.ipp::async_some` 有裸 `try/catch`，取消处理器注册时 op 已接管 handler。
- **改动**：数组失败走 CFG03 显式返回；审查 `prepare_batch noexcept` 余下的可抛操作，必要保护只在 `!defined(ASIO_NO_EXCEPTIONS)` 下编译。两后端按 Asio `detail/memory.hpp` 的写法只条件化 `try`、`catch` 和重抛，公共 `arm_cancel` / `cancel_target` 主体只写一次。异常开启时注册失败必须 `release_op<op>(p)->destroy()` 恰一次并原样重抛，未移交对象不得二次释放。保留同步 `throw_error` 语义。
- **验证 / 预期**：`tests/modes/slot_failure.cpp` 加 `mmsg.mode.rollback`（只在 eh）；用自定义关联 slot 的 `emplace` 抛可识别异常，空收包队列迫使 IOCP 走挂起分支。要求原异常、注册 1 次、目标分配释放平衡、用户回调 0、哨兵不变，后续同 socket 正常读。测 `mode.rollback, mode.oom, T11, Q02`，noeh 真编译由 CFG06 接续。

<a id="cfg06"></a>
### [ ] CFG06 · H.eh / H.noeh 和公共运行夹具

- **前置 / 证据**：CFG05。`asio/detail/throw_exception.hpp` 在无异常模式只声明了 `[[noreturn]]` 模板；单编一个空头不验证链接和错误语义。
- **改动**：`tests/modes/host_policy.hpp` 在正确 Asio 内联命名空间为 **noeh 测试宿主**提供与固定版签名一致的 `throw_exception` 定义（失败时打印并终止），每个需要实例化的 TU 均可见；实现 TU 须确保 `ASIO_SOURCE` 在任何 Asio 配置前，不能通过公共头替用户定义策略。`CMakeLists.txt` 定义 `mmsg_configure_mode(target mode exceptions)`，逐目标 PRIVATE 加模式、测试预期宏、`ASIO_NO_EXCEPTIONS` 和实际关闭选项（GCC/Clang `-fno-exceptions`，MSVC `/EHs-c-`，核对最终选项与 `_CPPUNWIND`，必要时按工具链条件处理 STL）。不可把选项传给全套依赖异常的原测试。
- **测试**：新增 `mode_main.cpp`、`mode_io.cpp`。`check_mode` 编译期核对 H/S/D、异常宏与编译器特征；`run_sync` 用组合算法传两包 2/3 字节、返回 2；`run_callback` 用 `*_some` 先挂收再发一条，校验来源、内容和各 1 次；`run_error` 同步 ec 与异步非法 flags 均 `(invalid_argument,0)`，无异常分支不触发终止钩子。普通异常加抛错码对照。H 组不编译任何实现 TU。
- **验证 / 预期**：测 `mode.H.eh, mode.H.noeh`。分别输出模式、实际异常配置、实测条数和次数。Release 同测，`--verbose` 看编译行，不接受只定义宏仍开异常。

<a id="cfg07"></a>
### [ ] CFG07 · S.eh / S.noeh 宿主独立实现

- **前置 / 证据**：CFG06。`tests/consumer/src.cpp` 是正常异常合并入口，不能覆盖关闭异常的独立提供者。
- **改动**：在 modes 工程复用 `asio_source.cpp`、`mmsg_source.cpp`，按异常配置分别编译，供 S 的两个可执行文件使用。两份提供者与业务 TU 都调用同一 `mmsg_configure_mode`；noeh 的宿主钩子对提供者可见。不得在 S 中混入 H 或复用另一个异常配置的对象。
- **验证 / 预期**：测 `mode.S.eh, mode.S.noeh, mode.split, G14`；两套 S 真实同步、异步、错误结果都与 H 一致。看各对象编译行，缺少钩子、未定义符号或重复符号均为失败。

<a id="cfg08"></a>
### [ ] CFG08 · D.eh / D.noeh 由真实共享库提供

- **前置 / 证据**：CFG07。头文件预处理无误不证明动态加载。Asio 的 `ASIO_DECL` 由第一次读 config 时的 `ASIO_DYN_LINK` / `ASIO_SOURCE` 决定。
- **改动**：在 modes 中为每格建独立 `SHARED` 目标，内含唯一合并实现 TU `shared_source.cpp`。提供者先定义 `ASIO_SOURCE`，再按需引入 noeh 宿主钩子，最后按 CFG01 顺序包含两个入口；业务侧必须没有 `ASIO_SOURCE`。两份 EXE 只编业务 TU，链接对应共享库和接口，不能偷编实现。相同工具链、CRT、编译模式、异常设置，Windows DLL 与 EXE 同配置可加载，Linux 用构建 RPATH。不要用自动导出所有符号掩盖 `ASIO_DECL` 错误。
- **验证 / 预期**：测 `mode.D.eh, mode.D.noeh`。Windows 用 `dumpbin /DEPENDENTS`、`/IMPORTS`、`/EXPORTS` 查 EXE 实际依赖对应 DLL 并导入其 Asio 符号；Linux 用 `readelf -d`、`nm -DC` 查 `NEEDED`、提供者定义 `posix_batch`、消费者从外部引用。不得只看生成文件后缀；没有工具可用等价平台原生命令或交接待核。

<a id="cfg09"></a>
### [ ] CFG09 · 六种模式共用协程与取消对照

- **前置 / 证据**：CFG08。原 `tokens.cpp` 内含主动 throw，不能把整套 T 测试直接改造成无异常程序。
- **改动**：新增 `tests/modes/mode_await.cpp`，加入六个业务目标。`run_await` 用具名协程、`co_spawn` 和外部结果对象；成功路径收发一条 3 字节，失败路径分别用 `as_tuple(use_awaitable)` 和 `redirect_error(use_awaitable, ec)` 收非法 flags。`run_cancel` 对真正挂起的一次 read 通过关联 slot 发 terminal，避免误测已完成的操作。资源活到所有完成；不可吞 `co_spawn` 结束错误。
- **验证 / 预期**：`ctest --preset debug -R "^mmsg[.]mode[.][HSD][.](eh|noeh)$" -V`。六格每格协程完成 1 次、收发各 1 条、内容正确、错误各 `invalid_argument,0`、挂起取消 `operation_aborted,0` 且哨兵未变。不得把普通 `use_awaitable` 失败路径承诺为无异常可恢复。

<a id="cfg10"></a>
### [ ] CFG10 · 编译合同交接（只读实现）

- **前置 / 证据**：CFG01–09。分离旧负例、六格、split、oom、rollback 是不同覆盖，不能互相折算。
- **验证**：Debug、Release 分别构建，`ctest --preset debug -R "^mmsg[.]mode[.]" -V`（9 项）及 `ctest --preset debug -L "^negative$" -V`，再跑矩阵；替换预设名重复 Release。核查 D 的依赖、S 的实现份数和 H 的零实现。不混用两配置产物。
- **预期**：本机 9 项全过，旧负例类型保持，旧矩阵 ON 各三项、OFF 只构建。将宿主自身实现入口、钩子和 ABI 限制交给 DOC02，另一平台验证归 RC02–04。失败仅定位到负责该模式的最小卡。
