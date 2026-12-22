# 构建收口 · Flash 执行计划（CMake + CTest）

<a id="dispatch"></a>
## 2026-12-21 · 构建计划已通过，当前无 CM 返工

[CM01-A](#cm01-a)、[CM06-A](#cm06-a) 均已独立复核通过，原 9 张卡的构建要求均已满足；Android 仍为 compile+link PASS / run NOT-RUN。日常直接使用[统一命令](#commands)，不依赖 Python 或 FE 索引。每卡交接前核对本次新增、清理、保留和未处理项，包含忽略目录。

[FD 工程纪律卡](flash-fix/15-discipline.md#results)已通过。[R7 取证缺口](flash-fix/14-fx06-r7.md#r7-results)不退回 CM。以下首轮复审、派发指令和原卡保留作历史记录。

## 2026-12-21 · 首轮复审记录：7 张 PASS，2 张退修

原 9 张均已执行。**只派下面两张追补卡**，原卡正文和复选框保留作历史合同，结论见各卡末尾。构建计划尚未关闭。遵守[项目纪律](../../CLAUDE.md)：直接调用 CMake、CTest 和已有目标，不新增或恢复临时跑测、验收、解析脚本，不重判 CTest 结果。

1. **A · 兼容入口** → [CM01-A](#cm01-a)（P1）。只改 `CMakePresets.json` 的两个字段，验证单配置 Ninja 和多配置 VS 的 `default`。
2. **B · 文档复现** → [CM06-A](#cm06-a)（P2）。派发顺序在 A 后；只改 `README.md` 的独立矩阵示例及紧邻说明，照抄验证。该示例不经过预设，A 的矩阵成功不替代 B。
3. **交接即停** → [独立复核条件](#recheck)。这不是第三张 Flash 工作卡。CM02–05、CM07–09 不重派；不做 R6 全量复验、R7 取证或 FX07。

> 给 Flash：先读项目纪律、当前派发顺序和原卡末尾的追补。只执行 **CM01-A**；若用户明确派发两张，A 验证通过后继续 **CM06-A**。缺平台或出现意外失败，保留命令、rc 和第一处失败，标明 `NOT-RUN` 或 `BLOCK` 后交接，不自行扩大修改范围或签收。

**复审证据范围**：以下 `E/` 指仓库下 `build/cm-evidence/`。Windows、Linux 验证副本与本次复审源码各 696 个文件一致；R6 独立快照受测文件 53/53、工具 2/2、Asio 头文件 636/636 已核。以下 PASS 只对应本次受审版本和列明的配置；隔离复现的失败与执行者交付的日志分开记录。

## 2026-12-20 · 原计划与命令合同

原计划共 9 张：5 张构建修改、1 张使用说明、3 张平台验证。目标是从空构建目录用 CMake 配置、编译，用 CTest 运行、筛选和定位失败。开发者不需要 Python、仓库历史日志或特定的工作目录。

### 原始边界和派发顺序（不重新派发）

- [原合同](udp-mmsg-extension-plan.md)不变。`CMakeLists.txt:12–29` 已有 `mmsg_on_asio` INTERFACE、`mmsg::mmsg`、C++20、`ASIO_STANDALONE`、Threads、Windows 库和顶层测试隔离，**保留，不重写**。`add_subdirectory` 不引入我们的测试、工具或全局编译选项。保留 `MMSG_ASIO_INCLUDE_DIR` 和 `BUILD_TESTING=OFF`。
- [R6 独立复审](flash-fix/14-fx06-r7.md#results)为 **FX06-R6 BLOCK**：17 类产品反例通过，FE 取证仍有缺口。这里是**独立的构建任务**，不修 FE、不撤销其合同、不执行 FX07。`CMakePresets.json` 已在 R6 清单内；若还要做 [R7 回读](flash-fix/14-fx06-r7.md#capture)，在 CM01 动手前保留可验签的 R6 源码副本，或让两项任务使用不同副本。构建输入变更后不能沿用 R6 签收，本计划也不替代将来另行授权的冻结和三端验收。
- 不改 `include/`、`third_party/`、现有 C++ 测试、`tools/`、旧卡和旧产物。不添加 Python/PowerShell/Bash 驱动、日志解析器、自制测试框架、下载依赖、打包发布或 CI。CMake 最低版本仍为 3.21，presets schema 3；不用 `--workflow`、`--fresh` 或机器绝对路径。
- **A · 原生构建**：[CM01](#cm01) → [CM02](#cm02) → [CM03](#cm03)。**B · 开发入口**：[CM04](#cm04) → [CM05](#cm05) → [CM06](#cm06)。按序串行，避免多人改同一文件。**C · 复验**：[CM07](#cm07)、[CM08](#cm08)、[CM09](#cm09) 共用 A+B 交付，彼此无依赖。缺平台标 `NOT-RUN` 并交接，不冒充通过。
- 根目录执行。`build/native/debug`、`build/native/release` 在本轮首次使用前必须为空或不存在；后续卡可增量使用本轮目录。已有同名非本轮树时换干净的源码副本，不删除目录、不覆盖 `build/default` 和 `build/r*`。源树可能无根提交，复制必须包含未跟踪源码和新增 `.cmake`，不能只用 `git archive`。不要提交或清理工作树。

<a id="commands"></a>
## 最终命令合同

以下 `debug` / `release` 入口已通过原生双端复审；`default` 仅作[兼容性验证](#cm01-a)。预先备好固定版 standalone Asio 1.38.2，或在配置时指定 `-DMMSG_ASIO_INCLUDE_DIR=<含 asio.hpp 的目录>`。首次配置只选本平台一组，之后可省略生成器参数。

```sh
# Windows x64 / VS 2022
cmake --preset debug -G "Visual Studio 17 2022" -A x64
cmake --preset release -G "Visual Studio 17 2022" -A x64

# Linux / Ninja
cmake --preset debug -G Ninja
cmake --preset release -G Ninja
```

```sh
cmake --build --preset debug
ctest --preset debug -N
ctest --preset debug
cmake --build --preset release
ctest --preset release
```

```sh
# 以下三个是仅测试预设，使用已构建的 Debug 树
ctest --preset smoke
ctest --preset negative -V
ctest --preset stress --repeat until-fail:20
# 任意配置可直接用 CTest 过滤；不要为每种组合再建预设
ctest --preset release -L "^negative$" -V
ctest --preset debug -R "^mmsg[.]J09$" -V
cmake --build --preset debug --target mmsg_check_consumers
```

## A · 构建配置和负例

<a id="cm01"></a>
### [ ] CM01 · 让单配置与多配置生成器选择相同的构建模式

- **前置 / 文件**：无；只改 `CMakePresets.json`。
- **问题与证据**：原文件只有 `default` 三联预设，configure 只设 `BUILD_TESTING`。`buildPresets.configuration` 和 `ctest -C Debug` 不会给单配置 Ninja 设置 `CMAKE_BUILD_TYPE`。`README.md:28–36` 也没有 Release 入口。
- **修法**：保留 `default` 三联、`build/default`、生成器可由用户选择，补齐 Debug。新增 `debug`、`release` 同名 configure/build/test 三联，目录 `${sourceDir}/build/native/${presetName}`。configure 设 `BUILD_TESTING=ON` 和 `CMAKE_BUILD_TYPE` 为 `Debug` / `Release`；VS 忽略后者，靠 build 和 test 各自的 `configuration` 选配置。每组 build/test 明确引用同名 configure。test 设 `output.outputOnFailure=true`、`execution.noTestsAction="error"`、`execution.jobs=1`，不设过滤器。不强制编译器、生成器、并行编译数或全局 flags。
- **验证**：`cmake --list-presets`、`cmake --build --list-presets`、`ctest --list-presets`；按[命令](#commands)配置两棵树，分别执行 `cmake --build --preset debug --target mmsg_udp_loopback` 和对应 release 命令，再对两配置跑 `ctest --preset debug -R "^mmsg[.]J01$" -V`（替换预设名）。追加 `ctest --preset debug -R "^mmsg[.]does_not_exist$"`，此处不要手工传 `--no-tests=error`。
- **预期**：两配置各 `1/1`，空选非零。VS 命令行实际可执行文件分别在 `Debug/`、`Release/`；Ninja 两个 `CMakeCache.txt` 的 `CMAKE_BUILD_TYPE` 分别正确。只看到测试显示的配置名不算验证。

**2026-12-21 复审 · CM01 BLOCK（仅 `default`）**。`debug`、`release` 已通过。`E/CM07/cm07-default-ctest-J01.log:10–26` 和 `E/CM08/remote-fetched/cm08-default-ctest-J01.log:10–26` 只证明 J01 各 1/1，未走依赖 `$<CONFIG>` 的子构建。

<a id="cm01-a"></a>
#### [ ] CM01-A · P1 · 补齐 `default` 的 Debug 配置和串行测试

- **前置 / 文件**：以本次复审版本为起点，只改 `CMakePresets.json`。不改 `tests/`、根 CMake、其他预设或 README。
- **问题与证据**：`CMakePresets.json:4–10,34–40` 的 `default` configure 只有 `BUILD_TESTING`，test 缺 `jobs`。单配置 Ninja 在生成时决定模式，build/test 的 `configuration` 不能补救。Linux `build/default/CMakeCache.txt` 实见 `CMAKE_BUILD_TYPE:STRING=`；对照 `E/CM08/remote-fetched/cache-checks.txt:1–16` 中专用两树为 Debug、Release。
- **独立复现**：`tests/CMakeLists.txt:291,327,354,380,423` 把空 `$<CONFIG>` 传给负例和矩阵。Windows 隔离 Ninja 树四项负例 **0/4，CTest rc=8**，均在 `tests/cmake/run_common.cmake:396–400` 报 `child CMakeCache.txt has no CMAKE_BUILD_TYPE`，未到预期诊断。Linux 重放生成的矩阵命令 **rc=1**，`tests/cmake/run_consumer_matrix.cmake:12–13` 报 `CONFIG must be set`。不能放宽这两处检查。
- **修法**：① 仅在 `configurePresets[name=default].cacheVariables` 增加 `"CMAKE_BUILD_TYPE": "Debug"`；② 仅在 `testPresets[name=default].execution` 增加数值 `"jobs": 1`。保留 `build/default`、`BUILD_TESTING=ON`、两处 `configuration=Debug`、`outputOnFailure`、`noTestsAction=error` 和生成器选择权。
- **验证**：用包含修订和固定版 Asio 的干净源码副本，Linux AArch64 / Ninja、Windows x64 / VS 各一份，均从不存在的 `build/default` 开始，不覆盖原树。每端只选对应的首条配置命令，再执行公共命令。不要传 `-D CMAKE_BUILD_TYPE`、`-C`、`-j` 或 `--no-tests=error` 掩盖预设缺项；`ctest --preset negative` 继承的是 `debug`，不能替代下列 `default -L`。

```sh
# Linux
cmake --preset default -G Ninja
# Windows
cmake --preset default -G "Visual Studio 17 2022" -A x64

# 每端
cmake --build --preset default --target mmsg_udp_loopback
ctest --preset default -R "^mmsg[.]J01$" -V
ctest --preset default -L "^negative$" -V
cmake --build --preset default --target mmsg_check_consumers
# 唯一预期非零的命令，单独记录 rc
ctest --preset default -R "^mmsg[.]does_not_exist$"
```

- **预期 / 交接**：
  1. 核 JSON 仅上述两处变化，`jobs` 为整数 1。Ninja 根和负例子缓存均为 `CMAKE_BUILD_TYPE:STRING=Debug`；VS 实际启动 `Debug/mmsg_udp_loopback.exe`。两端 J01 各 1/1，空选因无测试非零。
  2. 两端负例各 4/4、rc=0；`-V` 中四条 `-DCONFIG=Debug`，B02 命中本平台后端拒绝，G14 命中 header-only 拒绝，X04 分别命中缺失和重复的 Asio 符号，单份实现输出 `consumer ok`。只见 `Passed` 不算。
  3. 两端目标各 rc=0，`CM05 matrix` 和 `FX02 PASS` 均是 Debug，自检 16/16，两组 ON 各 3/3、两组 OFF 各 0 项且构建成功。交接两端原始输出及缓存位置。任一端缺证不报完成。

**2026-12-21 追补复核 · CM01-A PASS**。双端 `default` 为 Debug，J01 各 1/1、负例各 4/4、矩阵自检各 16/16，空选各 rc=8。负例原件见 `build/cm-followup/CM01A/win-ctest-negative.log:232`、`linux-fetched/linux-ctest-negative.log:278`。

<a id="cm02"></a>
### [ ] CM02 · 把 G14/X04 内嵌脚本原样拆出

- **前置 / 文件**：CM01；`tests/CMakeLists.txt` 和新增 `tests/cmake/{run_common,run_header_only_src,run_missing_src,run_duplicate_src}.cmake`。
- **问题与证据**：`tests/CMakeLists.txt:329–756,759–770,796–842,867–898` 把四个脚本作为长字符串写入构建目录，诊断解析、80 个样本和测试注册混在一起。现有工具还依赖构建目录中的 `-P` 路径（`tools/fx_evidence.py:941–959`）。
- **修法**：先在 CM01 配置树保留四个生成文件的副本。只将四段 `[=[ ... ]=]` 内的正文各搬到同名源文件；用 `configure_file(... COPYONLY)` 复制到原 `${MMSG_COMPILE_FAIL_DIR}`。保持 `include("${CMAKE_CURRENT_LIST_DIR}/run_common.cmake")` 在脚本运行时解析，不能在顶层展开。`fx01_*` 函数、预期字符串、负例命令参数、阶段目录、日志名、测试顺序一律不改。这张不碰 B02。
- **验证**：重新 `cmake --preset debug`；用 `cmake -E compare_files <旧副本> <新生成文件>` 逐个比较。构建 `mmsg_separate_smoke` 后执行 `ctest --preset debug -R "^mmsg[.](G14|G14[.]reject_header_only_src|X04[.]reject_missing_src|X04[.]reject_duplicate_src)$" -V`。
- **预期**：四文件一致，4/4。两个 X04 进程各 `80/80`；G14 负例命中 header-only 禁用诊断；0/1/2 份实现 TU 分别为缺失目标符号、`with_src` 运行输出 `consumer ok`、重复目标符号。若只有行尾差异，先核对 `.gitattributes` 并说明，不能改样本来对齐。

**2026-12-21 复审 · CM02 PASS**。拆分时四份正文仅 CRLF/LF 差异（`E/CM02/cm02-compare.log:9–12`）。`E/CM02/cm02-win-ctest-debug.log` 四项通过；`E/CM07/cm07-full-debug.log:1162–1166,1264–1268` 两组自检各 80/80，真实缺失、单份运行、重复实现对照成立。

<a id="cm03"></a>
### [ ] CM03 · 修复 B02 子构建写死 Debug、未跟随父工具链

- **前置 / 文件**：CM02；`tests/CMakeLists.txt`、`tests/cmake/run_common.cmake`、新增 `tests/cmake/run_backend_disabled.cmake`。保留 B02 现有小型源文件和子工程生成逻辑。
- **问题与证据**：原 `tests/CMakeLists.txt:260–304` 的 B02 不传配置、编译器和工具集，且 `--config Debug` 写死。`build/r6w-release/tests/mmsg.B02.compile_fail_disable_iocp/run.cmake:24` 可直接看到；两端 `Release/release-fx01.log:20` 也没有 `-DCONFIG=Release`。VS 会编 Debug，Ninja 子工程则未明确构建类型。原负例依然测到了后端拒绝，但不能证明 Release 子构建。
- **修法**：
  1. 将 `MMSG_COMPILE_FAIL_DIR` 的设置与建目录提前到 B02 注册之前。`mmsg_add_compile_fail_test(name define expected)` 继续生成专属源和子工程，把新脚本 `COPYONLY` 到原 `${fail_dir}/run.cmake`。`-P` 前传绝对 `COMMON_SCRIPT`、原 `SOURCE_DIR/BUILD_DIR`、两套 include、`MMSG_FAIL_DEFINE`、`FAIL_DEFINE`、`EXPECTED` 和 `CONFIG=$<CONFIG>`。按 X04 同名参数传 generator、platform、toolset、instance、CXX compiler/id/version、toolchain、是否多配置。
  2. 新脚本 `include("${COMMON_SCRIPT}")`，校验两处禁用宏一致且非空，调用 `fx01_run_configure`、`fx01_build(... mmsg_b02_compile_fail ... "build.log")`。在公共 configure 参数组装处**仅 B02** 追加 `-DMMSG_FAIL_DEFINE=...`，其余三个子工程的调用不变。不要再写一套 `execute_process` 或复制诊断判定器。
  3. 子配置失败、构建命令无法启动、构建成功、失败但未命中指定诊断都必须 `FATAL_ERROR`，显示配置、目标、期望和实际输出。只有实际编译非零且命中 `requires IOCP` / `requires the epoll reactor` 才成功。保留测试名、路径和 120 秒超时，不能用 `WILL_FAIL` 代替。
- **验证**：两树重新配置，分别跑 `ctest --preset debug -R "^mmsg[.]B02[.]compile_fail_disable_(iocp|epoll)$" -V` 和 release 版本。核子目录 `configure.log`、`build.log`、缓存。复制 `-V` 中那条 `cmake ... -P ...` 命令，仅换到新的子构建目录并把 `EXPECTED` 改为不可能的诊断，再独立运行一次，不改源码。
- **预期**：本平台各配置 1/1，子日志中确为对应配置和父编译器，实际禁用宏诊断正确；错误 `EXPECTED` 对照必须在诊断匹配处非零。用 CM02 的四项命令复查共享函数未破坏 G14/X04。

**2026-12-21 复审 · CM03 PASS**。`E/CM03/cm03-child-cache-check.log:1–24`、`E/CM08/remote-fetched/cache-checks.txt` 确认双配置及子编译器；禁用后端命中对应诊断。`E/CM03/cm03-neg-expected-{debug,release}.log` 的错误期望均被拒绝。上游空配置只退 CM01。

## B · 日常测试和消费入口

<a id="cm04"></a>
### [ ] CM04 · 用标签运行现有测试，不复制测试

- **前置 / 文件**：CM03；`tests/CMakeLists.txt`、`CMakePresets.json`。
- **问题与证据**：只有 `mmsg.descriptors.asio_loopback` 带 `smoke`，而 `tests/descriptor_smoke.cpp:17` 明确只调用原生 Asio。真实批量异步回环在 `tests/udp_loopback.cpp:345–382`。压力和负例目前需要手写长正则。
- **修法**：用 `set_property(TEST ... APPEND PROPERTY LABELS ...)` 给现有测试追加标签。描述符原有 `smoke` 保留一次；新增 `mmsg.J01`、`mmsg.Q05`、`mmsg.G14` 为 `smoke`。仅 `mmsg.Q06`、`mmsg.Q08` 为 `stress`。`negative` 为本平台 B02 禁后端、`mmsg.G14.reject_header_only_src`、`mmsg.X04.reject_missing_src`、`mmsg.X04.reject_duplicate_src`；B02 在注册函数内用 `${name}` 追加。不能选入正例 `mmsg.B02`、`mmsg.G14`。只新增三个同名 **test** presets，继承 `debug`，用 `filter.include.label` 精确锚定 `^smoke$` 等。默认全量仍包括所有组，不默认重复。
- **验证**：重配并完成 Debug 构建。三个预设先 `-N` 核全名，再分别实际执行。`ctest --preset debug -LE "^(negative|stress)$" -N` 核快速选集；`ctest --preset release -L "^negative$" -N` 核跨配置。全量 `-N` 与原始名单逐项比对。
- **预期**：分组各 **4 / 2 / 4**，快速选集 Windows 100、Linux 99；全量仍 106 / 105，名称、编号、目标、参数、超时不变（CM03 增加的 B02 参数除外）。不设置跳过、放宽失败条件或用 `until-pass` 重试。

**2026-12-21 复审 · CM04 PASS**。`E/CM07/cm07-N-*.log`、`E/CM08/remote-fetched/cm08-N-*.log` 与全量实际进程核对一致。smoke/stress/negative 为 4/2/4，快速选集 100/99，空选非零；`*-stress-repeat2.log` 中 Q06/Q08 各两轮收齐 1500/2048 且线程已 join。

<a id="cm05"></a>
### [ ] CM05 · 给现有消费者矩阵一个可重复调用的构建目标

- **前置 / 文件**：CM04；`tests/CMakeLists.txt`、新增 `tests/cmake/run_consumer_matrix.cmake`。不改 `tests/consumer/` 里的判据。
- **问题与证据**：`README.md:86–97` 只展示一组 ON 和配置 OFF。`tests/consumer/verify_matrix.cmake:31–49,614–638,780–785` 已有完整四组验证，但调用者必须每次准备新目录，且矩阵按设计验证仓库固定版 Asio。
- **修法**：仅在顶层测试子目录、非交叉编译的 Windows/Linux 增加 `add_custom_target(mmsg_check_consumers ... VERBATIM)`，不带 `ALL`，不注册父 CTest。用 `${CMAKE_COMMAND}`，在 `-P` 前传 `MATRIX_ROOT=${CMAKE_CURRENT_BINARY_DIR}/consumer-matrix`、`CONFIG=$<CONFIG>`、`GENERATOR`、`GENERATOR_PLATFORM`、父 `MMSG_ASIO_INCLUDE_DIR`。新脚本只做三件事：
  1. 校验配置非空；比较实际 Asio 路径与仓库固定版（规范化真实路径）。若父工程刻意换用不同 Asio，显式调用此目标时给出说明并非零，不能偷偷测另一份；常规构建、CTest 和显式 Asio 消费仍可用。
  2. **每次运行时**用 `string(RANDOM ...)` 生成 `${MATRIX_ROOT}/${CONFIG}/<唯一后缀>` 作为 `BASE_DIR`；遇已存在目录拒绝复用。打印完整目录，不清除历史结果，不在 configure 阶段固化唯一值。
  3. 直接 `include("${CMAKE_CURRENT_LIST_DIR}/../consumer/verify_matrix.cmake")`，沿用原脚本的生成、构建、CTest、File API 校验及失败退出。不另写 `PASS` 判定，不给库链接消费者。
- **验证**：重配后连续两次 `cmake --build --preset debug --target mmsg_check_consumers`，再跑一次 Release。确认普通构建不触发它；另用新目录 `cmake -S . -B build/cm-off -DBUILD_TESTING=OFF`，`ctest --test-dir build/cm-off -N`，显式请求该目标。
- **预期**：三次目录不同，每次自检 16/16，default/explicit 两个 ON 各 3/3、两个 OFF 各 0 注册且能构建；实现 TU 覆盖 `0/0、0/0、1/1`，产物配置正确。顶层 OFF 为 0 项，找不到该目标；原 `cmake -D... -P tests/consumer/verify_matrix.cmake` 仍可独立使用。

**2026-12-21 复审 · CM05 PASS**。`E/CM05/cm05-win-{debug-run1,debug-run2,release-run1}.log:4,63,112` 三个不同目录、16/16 和四组通过。两端 Debug/Release 的 ON/OFF、实现 TU 和实际产物配置符合合同。目标已传绝对路径，独立示例问题只退 CM06。

<a id="cm06"></a>
### [ ] CM06 · 同步对开发者真正有用的命令

- **前置 / 文件**：CM01–05；根 `README.md` 只调整 `Build and test` 的操作说明和 `Verify parent project isolation`。保留英文风格、历史结果、状态、API、验收链接和未授权记录。
- **问题与证据**：旧文档只有 `default` 及手动验证。`tests/consumer/CMakeLists.txt:22–59` 中 3 个进程实际只有 2 种编译模式。Android 是交叉构建，不能用宿主 CTest 代跑。
- **修法**：给出[最短入口](#commands)、`default` 兼容入口、`-N`/`-R`/`-L`、失败 `-V`、重复运行、单独消费者目标及固定版 Asio 限制。列一组不用 presets 的等价配置/构建/测试命令，Ninja 给 `-DCMAKE_BUILD_TYPE`，VS 给 `--config` 和 `-C`。注明 `BUILD_TESTING=OFF` 的纯接口库没有待编译的库实体。给出 [CM09](#cm09) 的 Android 两目标命令，解释不运行。不要声称 FX06 已通过。
- **验证与预期**：在本轮目录照抄一条普通用例、一条负例和一条标签命令，分别应命中 1、1 和相应组的实际数目；新空路径复查非预设入口能跑 J01。文档不引用个人路径、远端别名、Python 或 R6 日志作为构建前提。

**2026-12-21 复审 · CM06 BLOCK（仅独立矩阵示例）**。常规预设、过滤和手动 J01 的证据保留。`E/CM05/cm05-win-direct-verify-matrix.log:3,59–60,108–109` 成功的是绝对目录、Debug，不是 README 中的相对目录、Release。

<a id="cm06-a"></a>
#### [ ] CM06-A · P2 · 修正可直接复制的独立矩阵示例

- **前置 / 文件**：按[派发顺序](#dispatch)接 CM01-A。只改根 `README.md` 的 `Verify parent project isolation` 末尾独立矩阵段落和命令。保留英文、推荐的 `mmsg_check_consumers` 目标及其说明，不改验证器或预设。
- **问题与证据**：`README.md:203–209` 传 `-DBASE_DIR=build/consumer-matrix-manual`。`tests/consumer/verify_matrix.cmake:406–420` 将 `${BASE_DIR}/selfcheck` 写入模拟产物路径，又作为构建根传入；`:324–331` 对相对路径再拼一次根目录。隔离复现 **rc=1**，`FX02 selfcheck [good-separate] expected=TRUE actual=FALSE`，查找路径出现两次 `build/consumer-matrix-manual/selfcheck/`，尚未运行四组实际构建。
- **修法**：写明从仓库根目录的 Windows PowerShell 执行，`BASE_DIR` 必须是全新、绝对的目录，重跑换未占用的后缀。用下面的一行命令，路径使用正斜杠，含空格的参数整体加引号；所有 `-D` 在 `-P` 之前。不用个人路径、相对路径、占位符或 Bash 续行符。

```powershell
cmake "-DBASE_DIR=$($PWD.Path.Replace('\','/'))/build/consumer-matrix-manual" "-DGENERATOR=Visual Studio 17 2022" -DGENERATOR_PLATFORM=x64 -DCONFIG=Release -P tests/consumer/verify_matrix.cmake
```

- **验证**：在包含修订版 README 和固定 Asio 的干净副本，确认示例目录尚不存在。从 README 本身原样复制这一行在 Windows x64 / VS 2022 上执行，记录实际工作目录、命令、退出码及原始输出。不能换成手填的绝对路径、Debug、构建目标或旧日志。
- **预期**：rc=0，`good-separate` 为 `TRUE/TRUE`，`FX02 selfcheck summary: 16/16 matched`。四组均使用同一绝对根下各自的目录，两个 ON 各 3/3、两个 OFF 各 0 项且能构建。实际产物含 `Release/consumer_separate.exe`，结尾 `FX02 PASS: default-on, default-off, explicit-on, explicit-off (config=Release)`。只通过自检不能交付。

**2026-12-21 追补复核 · CM06-A PASS**。README 的 PowerShell 示例原样执行，绝对路径正确，Release 自检 16/16、四组通过，见 `build/cm-followup/CM06A/win-run.log:61,110`。

## C · 只验证交付，不改脚本

<a id="native"></a>
### 两个原生平台共用检查单

1. 对同一份最终源码，在各自干净副本按[命令合同](#commands)配置、构建 Debug 和 Release；两配置都先 `-N`，再 `ctest --preset debug -V --output-log build/native/debug/full.log`（Release 换预设和目录）。不要拿旧 Release 子集冒充全量。重新配置并增量构建一次，复跑 `smoke`，确认没有重复注册。用未占用的副本验证原 `default` 三联可构建并执行 J01。
2. 比对完整名单和实际完成数；无漏跑、跳过、超时。核 `smoke/stress/negative` 名单、B02 子构建配置及 X04 真实 0/1/2 TU 行。运行一次 `ctest --preset stress --repeat until-fail:2 -V` 验证入口，Q06、Q08 各执行两次，收齐 1500 / 2048，线程已 join。开发者可选 20 次；这里不是 FX 平台复验。
3. 双配置显式执行 `mmsg_check_consumers`。核 ON/OFF、实现 TU、产物配置及父 C++17 隔离。复查空过滤器无匹配时非零、顶层 OFF 时无测试。只保留 CMake/CTest 原始输出、命令、rc 和必要位置，不生成新索引或解析工具。

<a id="cm07"></a>
### [ ] CM07 · Windows x64 / VS 2022 / IOCP

- **前置 / 范围**：CM06；只写新的本机构建目录。**问题与证据**：多配置最容易把 Release 负例跑成 Debug；旧名单 `build/r6-win-evidence/Debug/listing.log:91–109`。
- **方法与预期**：执行[原生检查单](#native)。两配置各 **106/106**；W01–04、I01–09、禁 IOCP 的 B02 均在，不能包含 P/R。VS 两配置分别指向实际配置目录；B02 `build.log` 为所选 `--config` 且命中 IOCP 诊断。Release 的 `consumer_separate.exe` 在 `Release/`。

**2026-12-21 复审 · CM07 PASS**。Windows x64 / VS 2022 的 `E/CM07/cm07-full-{debug,release}.log:1271–1279` 各 106/106、rc=0。实际启动名单、IOCP 负例和配置目录已核。`default` 定点回归归 CM01-A。

<a id="cm08"></a>
### [ ] CM08 · Linux AArch64 / Ninja / epoll

- **前置 / 范围**：CM06；只写新目录，若用 `yukin-kunpeng`，不得覆盖 `~/mmsg_r6`。**问题与证据**：单配置需要在生成时明确模式；旧名单 `build/r6-linux-fetched/Debug/listing.log:91–108`。
- **方法与预期**：`uname -m` 确认 `aarch64`，执行[原生检查单](#native)。两配置各 **105/105**；P01–04、R01–08、禁 epoll 的 B02 均在，不含 W/I。根和 B02 子缓存的 `CMAKE_BUILD_TYPE` 均与实际配置一致，子编译器一致。Linux x64 仅作补充。

**2026-12-21 复审 · CM08 PASS**。Linux AArch64 / Ninja 的 `E/CM08/remote-fetched/cm08-full-{debug,release}.log:1296–1304` 各 105/105、rc=0。实际启动名单、epoll 负例和配置缓存已核。两端四轮共 422/422，不包含 `default` 全量验证。

<a id="cm09"></a>
### [ ] CM09 · Android arm64-v8a / API 24 交叉构建

- **前置 / 范围**：CM06；仅新 NDK 构建目录。**问题与证据**：`tests/consumer/CMakeLists.txt` 通过 `add_subdirectory` 消费库，主机不应尝试运行交叉编译出的程序。以 NDK r28c 绝对路径替换 `<NDK>`。

```sh
cmake -S tests/consumer -B build/cm-android -G Ninja "-DCMAKE_TOOLCHAIN_FILE=<NDK>/build/cmake/android.toolchain.cmake" -DANDROID_ABI=arm64-v8a -DANDROID_PLATFORM=android-24 -DCMAKE_BUILD_TYPE=Release -DBUILD_TESTING=OFF
cmake --build build/cm-android --target consumer_header_only consumer_separate --verbose
```

- **验证与预期**：编译参数命中 `aarch64-none-linux-android24`，两目标链接成功；用 NDK `llvm-readelf -h --dyn-syms` 检查两产物均为 ELF64/AArch64、存在 `sendmmsg` 和 `recvmmsg` 的 libc 导入。无设备记录 `compile+link PASS / run NOT-RUN`，不跑宿主 CTest。本卡不替代 [FX05](flash-fix/07-delivery.md#fx05-r6) 的四对象验收。

**2026-12-21 复审 · CM09 compile+link PASS / run NOT-RUN**。`E/CM09/cm09-build.log`、`cm09-artifacts.sha256`、`cm09-readelf-*.txt`：NDK r28c / API 24，复核两产物摘要、ELF64/AArch64 和 `sendmmsg@LIBC`、`recvmmsg@LIBC` 导入。无设备，不派重跑。

<a id="handoff"></a>
## 交接与停止条件

每卡回复：`卡号 / 修改文件 / 平台和生成器 / 命令与 rc / 预期→实值 / 关键日志路径 / 未测项 / 下一张可派卡`。预期失败要列具体原因。发现编译器、平台或源码问题，保留第一处失败，退回最小对应卡；不改 C++、不删测试、不扩大工作。A/B 可以先在一端完成，C 组验证最终版本。三端交接后停止，**只报告构建计划完成度，不自签 FX06、不发布 FX07**。

<a id="recheck"></a>
### 本次追补的独立复核条件

- Flash 只交两张追补的变更和新证据。原 `build/cm-evidence/`、R6 快照及历史日志只读。可用 CTest `-V --output-log <新日志>`、CMake 原始输出和命令退出码留证，不生成索引或新脚本。
- 独立复核者核对修复相对本轮基线只改两个指定文件；逐项核 [CM01-A](#cm01-a) 的 `default` 双端配置、负例、矩阵、空选和 [CM06-A](#cm06-a) 的 README 原样运行。缺证只退对应续卡。两项均独立 PASS 后才可关闭构建计划，不改变 FX06-R6 或 FX07 状态。
