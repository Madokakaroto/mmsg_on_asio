# FE · Windows / Linux 共用的验收取证卡

> **2026-12-21 · FE01–05 归档，停止返工。** [最终产品验收](../flash-final.md#contract)不依赖本页工具、单测或索引。保留 [R7 逐卡结论](14-fx06-r7.md#r7-results)，`F7/UT7/W7/L7/E7` 见[版本与证据](14-fx06-r7.md#r7-evidence)。下文仅供追溯，未经单独授权不执行、不修改、不删除。

## R7 原派发说明

> **2026-12-20 · [FX06-R6 结果与 R7 续卡](14-fx06-r7.md#dispatch)**。以下 R5/R6 为历史合同。仅在用户指定取证时执行相应 R7 卡尾；`F/UT/W/L/WI/LI` 坐标见 [R6-53](14-fx06-r7.md#r6-53)。构建任务走[构建计划当前派发入口](../flash-build.md#dispatch)，不联动 FE。

## R6 原派发说明

> **当前只执行 [R6 派发单](13-fx06-r6.md#dispatch) 中指定的卡尾续卡。** 下文 R5 原卡保留为合同。续卡坐标见 [R5-53](13-fx06-r6.md#r5-53)，`F` = `tools/fx_evidence.py`，`UT` = `tools/test_fx_evidence.py`。优先修现有函数，沿用两个文件、三条 CLI 和现有 `unittest`。五张续卡只补原合同缺口，不新增验证框架或 CTest。每步可独立验证、交接断点；同一张卡完成全部步骤才可交付。

这是 [R5 派发单](11-fx06-r5.md#dispatch) 的第 3–7 张工作卡。新增这组是为了解决 [FX03-R4](07-delivery.md#fx03-r4) 和 [FX04-R4](07-delivery.md#fx04-r4) 的同一个问题：两个进程输出一样，旧索引即使引用错了进程也会通过。**先证明工具拒绝坏证据，冻结后再用它验新候选。** 不以工具自检代替产品测试。

<a id="contract"></a>
## 共同边界和接口

- **只写** `tools/fx_evidence.py` 和 `tools/test_fx_evidence.py`，用 Python 3 标准库、`unittest`、`tempfile`。两端共用一份规则，只给平台差异传参。串行改这两个文件，不接入库、CMake、CTest 或消费者，不增加受测文件。`build/gen_r4_*_index.py`、[R4-53 的 W/L 原件](11-fx06-r5.md#r4-53) 只读；不得修改旧脚本后拿旧日志签收。
- **每卡验证**：从根目录 `python -B tools/test_fx_evidence.py -v`（Linux 可用 `python3`），列所跑测试名、正例、每个拒绝原因和退出码。每项负例只破坏一个条件，检查对应错误和键，不接受任意异常。可用短小的内存样本或临时目录；R4 的真实片段只验证解析，不依赖旧构建目录才能跑单测。前卡测试不得删除或跳过。双端最终各跑一次累计测试；若单卡只跑了一端，注明另一端待验。本组不需要提前执行 R5 全量。
- **最小数据结构**（可用 `dataclass`）：`Run` 持有候选清单 SHA、平台、配置、运行 ID、cwd、argv 数组、真实 rc、原始文件相对路径/编码/SHA、采集工具清单 SHA；`Block` 持有 Run、CTest 编号、完整名称、起止物理行、命令行、终态；`Key` 是 `(候选 SHA, 平台, 配置, 运行 ID, 完整测试名或独立命令名, 子场景/样本 ID, 记录类型)`；`Rule` 持有预期键、定位条件和判据；`Observation` 持有键、来源文件及行段、实值、关联命令记录及 rc。索引再写预期、比较结果和本次索引工具清单 SHA。子阶段另记其自身命令和 rc。
- **类型不能混用**：`actual-run` 是实际操作、真实构建诊断或探针值；`selfcheck` 是受控对照或判定器样本；`status` 只证明进程执行结果。无运行输出可供核对的旧断言在交接另列 `source-only` 和源码位置，不用其补实值缺口。静态推演、授权变异、`NOT-RUN` 单列，不能生成成功实测记录。
- **固定输入与输出**：平台 `win` / `linux`，配置 `Debug` / `Release`。`<E>` 是本轮本平台新证据根，`<F>` 是冻结目录，`<I>` 是新索引目录。以下 `<共同参数>` 表示 `--root <E> --candidate <F>/candidate-sha256.txt --tools <F>/tool-sha256.txt --platform <平台>`。路径含空格要按当前 shell 引用。FE01 实现 `capture`，FE05 实现 `build`、`verify`。FE02–04 只返回规则和观测，不自行写 PASS。

```sh
python -B tools/fx_evidence.py capture <共同参数> --config <cfg> --run <id> -- <命令及逐个参数>
python -B tools/fx_evidence.py build <共同参数> --index <I>
python -B tools/fx_evidence.py verify <共同参数> --index <I>
```

- **留档名**：`<E>/<cfg>/<id>.cmd.json` 与同名 `.log` 配对。必需 ID 见 [R5 留档清单](11-fx06-r5.md#capture)，不得从现有日志反推“本应有几次”。同一平台一套验收数据，不扫描相邻候选、旧目录或先前失败重试。附属记录放在 `<E>/<cfg>/<id>.stages/`，按 `tests/compile_fail_jobs/` 之后的相对路径保留。回传后按相对路径读文件，不能要求 Windows 本地存在 Linux 的绝对 cwd。
- **错误出口**：校验失败打印阶段、键、来源文件和行号（缺失时写预期范围）、期望、实值和原因，进程非零。CLI 参数错误与证据失败分开；不得 `except: pass`、缺项返回 `False` 后继续成功、截断实值再比较或用默认 `rc=0`。真实子链接按预期失败，不等于外层 CTest 失败。

<a id="fe01-r5"></a>
## FE01-R5 · 同一次调用的命令、输出和 CTest 边界

- [ ] `FE01-R5` **P1 · 采集与分块** · 前置：[R4-53](11-fx06-r5.md#r4-53) · 范围：共同结构、`capture`、名单和分块解析、相应单测。不要做场景判定。
  - **问题与证据**：`W/full-verbose.cmd.log` 缺对应命令和 rc，`W:381` 端口 59277，另一份 `W/full-verbose-full.cmd.log:383` 为 52524。`W:358–363` 在 J08 进程内打印 J09 自检，真正 J09 的同文在 `:374–379`。整文件按标签取第一处必然会串用。
  - **`capture_run(args, argv)`**：拒绝重复 ID、已存在目标或空 argv。启动前保存输入身份、实际 `cwd` 和分隔符 `--` 后的原始参数数组；`subprocess.run(..., shell=False, stdout=原始二进制文件, stderr=subprocess.STDOUT)` 只执行一次。关闭输出后保存真实 returncode、按字节算的 SHA 和完成标记；启动失败/中断留下失败记录，不伪造 rc。外层非零必须传出，不能边采集边重跑。不得让 `--output-log` 再写同一文件。对含 G14/X04 的执行结束立即归档 FE02/04 指定的原始阶段文件和摘要，不能等下一次同目录运行后再取。
  - **`load_run(path)` / `read_lines(path, encoding)`**：核对元数据必填、完成状态、路径与配置/ID、参数和日志 SHA；按实际编码严格解码，不可静默丢字符。保留空行、完整符号、分号和反斜杠，从 1 数物理行，CRLF 只算一次。命令记录或日志缺失、错配、未完成均失败。编译器与 CTest 编码不同时按文件分别记录。
  - **`parse_listing(run)` / `parse_blocks(run)`**：`-N` 取 `Test #编号: 完整名` 与总数；串行 `-V` 由 `Start 编号: 完整名` 开始，找到相同编号的 `Test command:`，以同名同编号的 `… Test #编号: … Passed/失败状态 …` 结束。记录命令并核对该测试实际参数和配置（`G13.versioned` 的程序不同，参数仍是 `G13`；脚本看 `-DMMSG_FAIL_KIND` 等）。只接受块内对应编号的输出；不得把 `105:` 当物理行号。`Start`、命令、超时设置、结束行都不是实值。结束状态只生成 `status`。重复编号/名称、未闭合、交叠、错前缀、失败、跳过、超时、空名单均拒绝。普通命令与消费者脚本不强行套 CTest 分块。
  - **验证与预期**：用当前解释器在临时目录各运行一个打印标记后退出 0 和退出 7 的子进程，确认逐个绑定 argv、cwd、输出、rc；再试重名、缺 rc、另一份日志替换、空文件。用两块同文、带空行的 CRLF 和 LF 样本检查起止行，分别破坏编号、终态和命令。正例能区分两块，坏例均指明具体缺口。按共同命令跑累计测试。

**[R5-53](13-fx06-r6.md#r5-53) · FE01-R5 BLOCK**：保留同一次调用采集、原文摘要、区间及终态检查。`W:716,765` 实际分别执行默认、版本化程序且参数均为 `G13`，本轮没有发现跑错程序。退回的是工具无法可靠识别错配。

<a id="fe01-r6"></a>
- [ ] `FE01-R6` **P1 · 把运行 ID、命令、rc、名单和实际程序绑定** · 前置：[R5-53](13-fx06-r6.md#r5-53) · 范围：[共同两文件](#contract)的运行/分块入口和对应单测。
  - **问题与证据**：`F:232–275,387–409` 没把 `log_file` 和实际程序绑定到指定运行；`F:2058–2075` 仅 `kind=="command"` 统一检查 rc，`:2119–2126` 只比名称。`UT:764–775` 用不完整的 G13 块测交换，会先因缺项失败。下述错配均为静态推演。
  - **步骤 1 · 运行**：`load_run` 要求 `<cfg>/<id>.cmd.json` 与同目录 `<id>.log` 配对，校验 ID、平台、配置、cwd、argv、完成状态和摘要。保持 `capture` 能如实记录失败；在 `collect_observations` 加统一的 `validate_run(run, kind)`，所有正式外层命令（含名单、CTest、消费者）均需整数 rc=0。子构建预期非零只由 FE02 处理。按运行平台解析路径，回传后不要求原 cwd 在本机存在。
  - **步骤 2 · 名单**：复用 `_ctest_config/_ctest_test_dir/_ctest_filter`，从本配置的 `configure -B` 解析构建根，与 `build`、`-N` 和 `-V` 对齐。检查配置、选集、串行执行参数；Debug 全量无过滤，重复进程只执行对应 Q06 或 Q08，Release 各按[指定子集](11-fx06-r5.md#capture)。`validate_selection` 比较固定预期名、对应 `-N` 与实际 `(编号,完整名)` 的一一关系；重复组用 Debug 名单取编号。编号不要求在子集内从 1 重排。
  - **步骤 3 · 进程**：`parse_blocks` 对每个 `Test command:` 调 `validate_block_command`。按 `tests/CMakeLists.txt` 注册建立目标/参数映射，普通项校验目标、参数、构建根和适用的配置目录；descriptors 和 G14 正例无参数，G13 两版参数相同但目标分别是 `mmsg_algorithms`、`mmsg_algorithms_versioned`。G14/X04 负例核 `-P` 脚本、`BUILD_DIR`、`MMSG_FAIL_KIND` 和 `CONFIG`，B02 核本后端的脚本和禁用宏，不要求它传 `CONFIG`。保留含空格的引号及 Windows 反斜杠。
  - **验证与预期**：按[单卡自检](13-fx06-r6.md#capture)用合法两块、各自完整 16+16 行先通过，再只交换可执行名，报具体程序错配，不得以缺场景通过自检。另分别试同摘要异名日志、完好输出仅将外层 rc 改为 7（列表/全量/消费者）、错参数/配置、同名异编号、Release 多跑一项、错 kind。逐一拒绝，给出 ID、预期和实际；采集失败记录仍可查。交出一致的 `Run/Block` 边界和错误类别给后卡。

**[R6-53](14-fx06-r7.md#r6-53) · FE01-R6 BLOCK**。实际执行的 114 份命令记录均已核对，保留日志配对、外层 rc、程序及参数检查。退回的是正式入口可能漏检错命令，不是本次跑错测试。

<a id="fe01-r7"></a>
- [ ] `FE01-R7` **P1 · 让正式采集路径使用已有选集判据** · 前置：[身份与单卡约定](14-fx06-r7.md#capture) · 只改 `F` 的 `collect_observations/validate_selection/check_blocks` 和 `UT`。
  - **问题与证据**：`F:552–740` 已有判据，仅 `:3623,3700` 调用。`:3806–3809,3872–3891,3901–3917,3953–3960` 的全量、压力、Release、消费者没有走同一入口。`:3889` 未传名单。`:615` 的错 ELF 命令分支读了仅探针分支赋值的 `joined`。`UT:309–350` 直接调用辅助函数，不能证明正式入口接通。
  - **修法 1**：在正式 `build/verify` 共用读取路径上，取得相应配置的 `build_root` 后，每个 `kind` 都走 `validate_selection`；名单仍传已解析的 `(编号,完整名)`。不重复校验或吞掉异常。`readelf` 错误以当前 `argv` 构造诊断。消费者先验 `-P`、脚本及之前的 `-D`，再查输出。
  - **修法 2**：全量与 Release 继续对相应名单；按运行 ID 从 Debug 名单只选对应 Q06 或 Q08 的唯一一对，传给 `check_blocks`，要求实际也只有该块。不能只调用 `bm.get(t)` 或只比名称。G13 两个目标及参数映射不变。
  - **验证与预期**：经正式读取路径先通过合法对照，再分别改 `W/Debug/Q06-01.cmd.json:7–13` 式样本的 `-R`、删 `-j 1`、换编号、加第二块、给全量加过滤、换 Release 子集、删消费者 `-P`、换 ELF 程序。另用各自完整 16+16 的两版 G13 仅换程序名。每例须定位运行 ID 和具体错配，不接受 `UnboundLocalError`、空块或别的缺项作为拒绝证明。按[共同验证](14-fx06-r7.md#capture)交接。

**2026-12-21 · FE01-R7 BLOCK（暂停）**

- **保留**：`F7:4279–4283,4381–4409,4619–4638` 已统一校验命令，将压力进程绑定到 Debug 名单的编号和名称。未发现 R6 实际执行了错误选集。
- **问题与证据（静态）**：`F7:510–517,539–540,718–724,750–756` 只取首个 `-R` 值。给全量命令加入 `--tests-regex`、`-E`、`-L` 或 `-LE` 不会在选集检查处被拒绝。`UT7:643–685` 的全量和 Release 负例日志只有换行；`:745–773` 的 G13 正例只排除一种报错，不要求整个正例无错误。
- **最小修法与复核条件**：仅在现有命令检查处限定各类运行允许的筛选参数，拒绝额外、重复或冲突的选集。为全量、Release 和两版 G13 补完整有效基线，先断言无错误及实际命中，再分别只换一个过滤条件或程序名。预期精确指出配置、运行 ID 和错配原因；空块、漏名单或其他失败均不算。

<a id="fe02-r5"></a>
## FE02-R5 · X04 每进程的样本与真实子阶段

- [ ] `FE02-R5` **P1 · 只实现 X04 规则** · 前置：[FE01-R5](#fe01-r5)、[FX01-R5A](07-delivery.md#fx01-r5a) 的最终样本和单卡输出。
  - **问题与证据**：`W/INDEX.txt:185,188` 都指向 `W/release-fx01.log:117`，缺失为 #105，重复应为 #106 的 `:207`。`L/INDEX.txt:206,209` 都指 `L/release-fx01.log:140`，重复应为 #105 的 `:253`。只有汇总，无法证明每个样本执行，且多行输入不能按一行截断。
  - **`x04_rules(config, test)`**：分别为 `mmsg.X04.reject_missing_src` 和 `mmsg.X04.reject_duplicate_src` 建规则。每个进程都执行 missing、duplicate 两类样本，不能按进程名删掉另一类。以 R4 `tests/CMakeLists.txt:533–592` 的显式 `fx01_expect` 和两处 `foreach` 展开，独立固定原 70 个 `(kind,id)`、接受/拒绝及预期实体，再补 [10 个指定键](07-delivery.md#fx01-r5a)。两配置各两进程，每进程 80 个唯一样本和独立汇总。汇总数量由规则集算出；不解析待验日志生成预期集合。
  - **`read_x04_samples(block)`**：在该块中由 `FX01 selfcheck [kind:id]` 开始，到该样本最后的 `result=match` 或 `result=MISMATCH` 为止，保留全部连续行。若先遇下一条、汇总或块尾则报截断。按固定字段边界解析，不能按空格、分号或任意单引号拆 C++ 签名。逐项核 expected 与 actual 的实体、完整字段和命中原行；拒绝例要求空，接受例核实目标确实在指定诊断行，混合例必须是输入第二行。每个样本及本块 `FX01 selfcheck summary` 都是 `selfcheck`；跨块同文本不可替用。
  - **`read_stage(run, kind, name)` / `read_x04_link(block)`**：核对本块命令的 `BUILD_DIR`、kind、配置和子工程配置输出。取 `<id>.stages/<kind>/build/` 内原始 `COMMAND:`、`EXIT_CODE:`、完整输出与摘要。两组 `configure.log`、`user_objs.log` 须 0；`missing_src` 下 `missing_src.log` 非零、`with_src.log` 和 `with_src_ctest.log` 为 0 且后者的子测试输出 `consumer ok`；`duplicate_src` 下 `impl_obj.log`、`impl_dup_obj.log` 为 0，`duplicate_src.log` 非零。不要把 `with_src_ctest.log` 的命令摘要当完整外层 argv。
  - **实值判据**：逐组对照 `verdict`、`matched line`、结果行与原始失败阶段的同一诊断。只取真正缺失/重复的目标，按 FX01 的精确字段、码和实体范围校验；命令、引用者和脚本“已命中”文案不是链接错误。0、1、2 TU 分开列为 `actual-run`，外层 rc 和各阶段 rc 分列。
  - **验证与预期**：短样本测两块同汇总、分号、多行、正确子级非零。负例用同样汇总但漏一个键再重复另一个、错 kind、截掉第二行、用路径码替代诊断码、复制 missing 汇总给 duplicate、把子链接 rc 改 0 或删去 `consumer ok`。逐一拒绝。按共同命令回归；对 FX01 单卡新日志核每进程 80 条，旧 70 条只能作解析样本。

**[R5-53](13-fx06-r6.md#r5-53) · FE02-R5 BLOCK**：两个进程的真实链接行已正确分开，双端四套阶段归档的 SHA 独立校验通过。`W/Release/release-fx01.log:129–133,231–235`、`L/Release/release-fx01.log:152–156,277–281` 有独立汇总和链接。保留逐样本解析，补齐工具内的来源校验和观察键。

<a id="fe02-r6"></a>
- [ ] `FE02-R6` **P1 · 绑定 X04 样本、原始诊断与 0/1/2 TU** · 前置：[FX01-R6A](07-delivery.md#fx01-r6a)、[FE01-R6](#fe01-r6) · 仅两文件的 X04 规则、共享阶段读取及对应单测。
  - **问题与证据**：`F:967–1070` 以整行包含诊断码和任一已知子串判成功，漏 LNK2001；`W/Debug/full-verbose.stages/missing_src/build/missing_src.log:8–10` 同时有合法 2019、2001。现实现不验阶段摘要、目标或与原始行的一致性。`UT:330–347` 把 `COMMAND: x` 当正例；`:306–318` 改为 79/80 并非同文错位。`F:1965–1975,2174–2191,2320–2344` 没把汇总和各 TU 结果独立入账。
  - **步骤 1 · 固定样本**：只同步 `X04_SAMPLES` 的两个新输入，键数不变。`read_x04_samples` 除现有实值外核 `expected_symbol/expected_line` 与固定表；每个进程只接受一个完整汇总，取其物理行。Debug/Release 同用一个块读取函数，各进程 80 个 `selfcheck` 和 1 个 `summary` 自检键；不从日志学习期望。
  - **步骤 2 · 阶段来源**：`read_stage` 对本次 `<id>.stages/SHA256SUMS` 中的相对路径逐文件验原始字节，必需阶段不得缺失或重名。取本阶段 `COMMAND/EXIT_CODE/OUTPUT`；按 FE01 的父命令核实源/构建目录、配置、生成器及适用的编译器、`--target` 或子 CTest 参数。配置阶段按生成器区分 VS 与 Ninja，参考 `L/Debug/full-verbose.stages/missing_src/build/configure.log:1`。共用读取的 G14 仍须因原 `#error` 失败。保留原卡列出的 5+5 个 X04 阶段及 rc 判据。
  - **步骤 3 · 链接实值**：`read_x04_link` 取本块唯一 `verdict/symbol`、`matched line`、结果行，剥去 CTest 与夹具前缀后与同 kind 原始阶段输出的完整诊断对齐。仅提取诊断位置的码和紧邻目标，MSVC 缺失 2001/2019、重复 2005，GNU/lld 按原卡前缀。用 `tests/CMakeLists.txt:341–373` 已核实的完整字段精确比较，不搜引用者、路径或任意子串，不实现通用 C++ 符号分析。核 `verdict` 和结果所报字段一致。
  - **步骤 4 · 交给 FE05**：同一规则同时供 `required_keys` 与采集调用。保留各进程的外层命中行，另将 missing 下 `tu0`（缺实现诊断）、`tu1`（链接成功、子测试 `with_src` 的 `consumer ok`），duplicate 下 `tu2`（重复诊断）按 `actual-run` 分列。各自记录原始阶段文件、行段、阶段命令和 rc，关联外层运行和块；不把外层 0 写成子链接 rc。
  - **验证与预期**：临时目录中先通过两块同汇总、0/1/2 TU 和合法 LNK2001；只把 duplicate 索引指向 missing 的同文行，交 FE05 拒绝。分别破坏 SHA、目标、配置、原始诊断、引用者归属、路径串码或子测试成功行，逐一定位。测内容错误时重新计算**临时样本**摘要，确保不是因过期 SHA 被拒。新两例必须接受正确拒绝结果、拒绝 R5 旧输入。按[单卡自检](13-fx06-r6.md#capture)交付，不改 CMake。

**[R6-53](14-fx06-r7.md#r6-53) · FE02-R6 BLOCK**。两个新输入、每块 80 键和独立汇总、阶段摘要、真实 0/1/2 TU 均已核实。实际索引没有 TU 键；诊断错配风险为静态推演。不改已通过的 [FX01-R6A](07-delivery.md#fx01-r6a)。

<a id="fe02-r7"></a>
- [ ] `FE02-R7` **P1 · 从原始子阶段生成独立 TU 记录** · 前置：[FE01-R7](#fe01-r7) · 只改 `F` 中下述函数与 `UT`。三步串行，每步可单独交接。
  - **问题与证据**：`F:1678–1695` 查目录子串和 `--target` 存在，未比目标；`:1757–1761,1785–1798` 允许整行包含字符串、截短行互相包含。`:3793–3794` 丢弃 `x04_stage_checks` 的结果，`:3468–3470,3511–3514` 只声明外层 `link`。`WI:1398,1481 LI:1345,1428` 仍是外层 rc=0，不能说明子链接返回值。
  1. **`read_stage`**：按父 `Test command` 和 `kind` 校验真实子目录、配置与可用生成器参数。`configure.log` 的 `-S/-B/-G`、VS `-A` 和实例、Ninja `CMAKE_BUILD_TYPE/CMAKE_CXX_COMPILER` 与外层对齐。阶段 `COMMAND` 是展开后的文本，`Visual Studio 17 2022` 和 `Program Files` 内有空格，按参数边界与完整预期值比，不按空格生切。构建阶段的 `--target` 必须是日志对应的 `user_objs/missing_src/with_src/impl_obj/impl_dup_obj/duplicate_src`；G14 的 `build.log` 对应 `header_only_src`。保留 `with_src_ctest` 单独规则和摘要检查。
  2. **`read_x04_link`**：在诊断头识别 MSVC 2001/2019 或 2005、GNU 或 lld 缺失/重复前缀，只提紧邻的目标字段，精确对照已核实的字段和实体。外层去掉 CTest 与夹具前缀后必须等于原始完整诊断行，拒绝路径码、引用者、截断或只含目标的片段。返回命中的阶段物理行，不能用第一条同类错误代替。
  3. **`required_keys`、`collect_observations.add_x04`、`Observation`**：保留外层 `link`。每配置 missing 块追加 `tu0`（`missing_src.log` 命中行、非零）、`tu1`（`with_src.log` 构建成功且 `with_src_ctest.log` 的 `consumer ok` 行、0），duplicate 块追加 `tu2`（`duplicate_src.log` 命中行、非零）。类型均 `actual-run`，每端两配置共 6 个 TU 键。传原始阶段相对路径、行号、命令、rc 和外层块/命令/rc 给 [FE05-R7](#fe05-r7)；记录写出和回读共用字段，不能把外层 0 当子 rc。
  - **验证与预期**：临时样本先通过合法两块及三个阶段，含有空格的 Windows 路径。再分别换目标、生成器、编译器、目录后缀、截短命中行、把已知符号只放引用者、把码只放路径、将子 rc 改 0 或删 `consumer ok`。保留合法 LNK2001 和 GNU/lld 对照。逐项重算临时摘要，拒绝须命中实际错误；`W/Debug/full-verbose.stages/missing_src/build/with_src_ctest.log:2,18` 是单份实现参考。按[共同验证](14-fx06-r7.md#capture)交接。

**2026-12-21 · FE02-R7 BLOCK（暂停）**

- **保留**：两端各 6 个 TU 键已落盘。`W7:1172–1173` 的 `tu0/tu1` 对应 `missing_src.log:8`、`with_src_ctest.log:18`，子 rc=1/0；`L7:1083` 的 `tu2` 对应 `duplicate_src.log:8`、子 rc=1。不是原夹具再次失败。
- **问题与证据（静态）**：`F7:1960–1974,2004–2012` 的 Linux 分支只认 GNU 诊断，不认 lld 的 `undefined symbol:` / `duplicate symbol:`；样本表有 lld 文本不等于正式阶段支持。`F7:2051–2113` 已找到与外层整行相等的 `stage_line`，但 `F7:4465–4491,4505–4528` 又取首个同符号行，可能把第二个对象的诊断归到第一个对象。`UT7:1134–1147` 同改 include 路径和生成器，只断言 `define mismatch`，没有测到 `F7:1865–1869` 的生成器拒绝分支。
- **最小修法与复核条件**：在现有诊断头解析中补两种 lld 前缀，`tu0/tu2` 直接沿用已核对的文件、行号、原文和子 rc。构造同符号、不同对象、外层命中第二行的样本，写出与回读都必须指到第二行。分别验证合法 MSVC/GNU/lld、截短行和仅引用者；只换 `-G` 时须命中 `stage configure generator mismatch`。保留原 80 个夹具样本，不改 CMake。

<a id="fe03-r5"></a>
## FE03-R5 · G13 双向矩阵和 Q06/Q08 逐次收齐

- [ ] `FE03-R5` **P1 · 只实现三种多行场景** · 前置：[FE01-R5](#fe01-r5)。本卡不依赖 FE02 的结果；同文件串行。
  - **问题与证据**：`W:724–755,773–804`、`L:704–735,753–784` 每端实际有 32 条预投、32 条完成；索引只留下 16 条完成，遗漏 `send_to/send`。`W/INDEX.txt:191`、`L/INDEX.txt:159` 指 `Q06-01.log:26`，缺 `:25` 的 join。`Q08-01.log:16` 是探针，`:19–20` 才是收齐和正式操作。
  - **`g13_rules(test)` / `read_g13(block)`**：`mmsg.G13` 与 `mmsg.G13.versioned` 各自生成 `send_to/send/recv_from/recv` × `(0,cond)/(cond)/(0,callback)/(0,cond,deferred)` 的 16 个完成键；两个 recv 方向各形式另建 packet 1、2 共 16 个预投键。按方向、形式、阶段、包号定位，不允许用 `presend-selfcheck` 充正式行。每对都要先 `a1` 后 `b2`，期望/实际各 2 字节、`ec=ok ok=1`，再出现该组完成。
  - **完成判据**：逐组 `calls=1 ec=ok ok=1 head_bytes=2`。仅 `(0,callback)` 四组 `n=2`、尾长 2，其余十二组 `n=1` 且保留尾哨兵。发送对端首包 `a1`，次读无条件 `b2`、有条件 `would_block`；接收有条件必须真读 `b2`，仅两个无条件接收 `second=NOT-RUN`。预投 4 个样本（含包号）、汇总和复读对照单列 `selfcheck`。
  - **`pressure_rules(test, run_id)` / `read_pressure(block)`**：Q06、Q08 每种在 `full-verbose` 及各自 `01` 至 `20` 的独立进程都建规则。逐次定位 `ready`、`initiated` 或 `dispatched`、`after join`、正式操作，要求顺序正确；join 与结果至少两个独立键。同进程 join 的 `received=1500/2048`、`ready=complete=joined=exited=1`，`timed_out/errors/exception/missing=0`。不能从另一次补 join。
  - **正式与自检**：Q06 同时核 `[recv]` 条数、逐槽 1500 和首错 −1，`[send]` 发起时 0、终点 1500、解码 1500、无坏包、`ok=1`，从 trace 验 0 到 1500、每步 1–16、轮数与记录一致且 ≥94。Q08 的 `[operation]` 而非 `[probe-before-reset]` 要求 `execute_calls>0 inline_calls>0 max_depth=1..8 depth=0`、条件 0 至 2047、首错 −1、完成一次 `(ok,2048)`。探针、错序/步长、零执行/深度等对照另列，不能把观察到的 94 轮或内联 2048 次写成唯一合法值。
  - **验证与预期**：用两块同形的 G13 验每进程 16+16 和 12/4；移除发送、交换包序、串版本、重复完成均失败。分别去掉一次 Q06 join、交换两个 run 的行、改 `joined=0`、步长 17、只留 Q08 探针或深度 9 均失败。用合法非固定轮数、不同正内联次数作正例。每端正式验收应有 40 个独立重复进程外加全量中的两块。按共同命令回归。

**[R5-53](13-fx06-r6.md#r5-53) · FE03-R5 BLOCK**：双端 G13 两进程各 16 条预投和 16 组完成均已找到；80 份独立压力记录全部收齐、join、退出。本卡不改 `algorithms.cpp` 或 `composed_loopback.cpp`。退回数值边界、跨行关系和自检键。

<a id="fe03-r6"></a>
- [ ] `FE03-R6` **P1 · 检查真实 n，关联同一次发送的统计与完整轨迹** · 前置：[FE01-R6](#fe01-r6) · 仅两文件中的 G13/Q06/Q08 规则、字段辅助函数和对应单测。
  - **问题与证据**：`F:1278–1310,1334–1338` 中 `n=1500` 可命中 `expected_n=1500`，Q08 同理。`W/Debug/Q06-01.log:26–27` 的 `rounds` 在统计行而非 trace 行，旧检查不会交叉比较，且强制 `max_step=16`。`F:1115–1148,1210–1225,1229–1264` 自检未独立入账。
  - **步骤 1 · 精确字段**：在 `_q06_validate/_q08_validate` 使用完整键、完整数值边界的读取函数，例如 `read_scalar(text, name)`；仅用于没有嵌套同名键的片段，缺失、重复、非整数均报具体字段。按场景标签定位，不以数值正确作为定位前提。Q06 收、Q08 正式操作的 `calls=1 ec=ok n=1500/2048` 分别与 `expected_n` 独立比较；Q08 的 `execute_calls/inline_calls` 不可充 `calls`。保留原卡的逐槽、首错、深度、条件轨迹、join 及时序判据。
  - **步骤 2 · 同块交叉检查**：`read_pressure` 在同一 run 的 `send` 后取得 `send.trace`，`check_send_trace(stats, points)` 核首尾 0/1500、每步 1–16、`rounds=len(points)-1>=94`、`trace_entries=len(points)`、`max_step=max(差分)`，不能把接收 `trace_totals` 当发送轨迹。全量和 20 次独立运行共用一条读取路径。
  - **步骤 3 · 自检分账**：`g13_rules/read_g13` 在两个进程分别按 `(sample,packet)` 建 4 项、1 个汇总、1 个复读对照，见 `W:719–728,768–777`；保留正式 16+16 和平台对应 `would_block`。`pressure_rules` 对 `W:913–915,921–926,941,946–948` 的收发对照、重置前探针、零执行/深度 9/合法样本按名建立 `selfcheck`，同一行的多个样本可共用行号但键和值必须不同。类型从规则传给全量与重复组，不写死 `actual-run`。
  - **验证与预期**：按[单卡自检](13-fx06-r6.md#capture)只改真实 `n` 为 1499 或 2047（保持 `expected_n`），只改 `calls` 或 `rounds`、只改 `max_step`、漏一次 join、删一条同名不同包号自检，均拒绝且指明键。合法轨迹 `0,15,…,1500` 应接受 100 轮、101 点、最大步长 15；Q08 正内联次数不锁死 2048。交付键及类型给 FE05。

**[R6-53](14-fx06-r7.md#r6-53) · FE03-R6 BLOCK（仅同行拆键）**。保留真实 n、跨行轨迹、可变步长、G13 双版本及压力判据；80 次独立压力运行通过，`UT:667–737` 的数值对照不退修。

<a id="fe03-r7"></a>
- [ ] `FE03-R7` **P2 · 只拆 Q06 的三个 trace 拒绝样本** · 前置：[FE01-R7](#fe01-r7) · 仅 `F` 的 Q06 规则、取值与 `UT`。
  - **问题与证据**：`W:915 L:895` 和 `W/Debug/Q06-01.log:22` 每行有三个 `sample=... accepted=0`。`F:2061–2063,2235–2237` 合成一个 `selfcheck.trace-rejects`，见 `WI:15,847 LI:825`，不符合原卡步骤 3。
  - **修法**：`pressure_rules` 用固定键 `selfcheck.trace.{single,duplicate,short}` 分别对应 `trace([0])`、`trace([0,0,total])`、`trace([0,100])`。`read_pressure` 按样本边界取各自片段，核一次且 `accepted=0`，排除末尾 `expected=`。全量和重复组共用同一提取，三个 `selfcheck` 可同物理行，`actual` 各有对应样本和判值。`required_keys` 同步去掉旧合并键，不保留第四条。
  - **验证与预期**：同一行得到三个不同键和片段；分别删除、重复或只将中间样本改成 `accepted=1`，须拒绝且指出具体样本。每端 1 个全量块和 20 次独立进程各有三键，其余压力规则不变。按[共同验证](14-fx06-r7.md#capture)交接，不重新发送数据包。

**2026-12-21 · FE03-R7 BLOCK（仅重复样本定位，暂停）**

- **保留**：`W7/L7:15–17` 对应 `Debug/Q06-01.log:22` 的三个独立片段，均为 `accepted=0`。两端各 63 条，即 21 次 × 3 键；不退回 Q06 压力测试。
- **问题与证据（静态）**：`F7:2387–2398,2755–2776` 从 `single` 开始，发现集合不符只查缺失项。若三种都在而 `trace([0,0,total])` 多一次，类别为 `duplicate`，键却沿用 `selfcheck.trace.single`。`UT7:1454–1465` 仅检查含 `trace`，误定位也能过。
- **最小修法与复核条件**：按具体样本计数，先查重复或缺失身份，再取该样本片段。对三种样本分别只重复一次，断言运行 ID、完整键、类别和来源行；中间项应为 `selfcheck.trace.duplicate` / `duplicate`。保留删除与 `accepted=1` 对照，合法行仍只产生三键。

<a id="fe04-r5"></a>
## FE04-R5 · 其余必需场景与记录类型

- [ ] `FE04-R5` **P2 · 只补规则清单和平台差异** · 前置：[FE01-R5](#fe01-r5)、[FI02-R5A](02-api.md#fi02-r5a) 的两组新实值和 5 个样本。复用共同结构，不再写分块或汇总器。
  - **问题与证据**：R4 两端 257+274 条全部记作 `actual-run`。`W/INDEX.txt:168–169`、`L/INDEX.txt:158,199,203` 将命令或 Start 写为观测；`W:358–363` 与 `:374–379` 还会因测试内标签相同串块。不能用“存在这个词”判成功。
  - **`common_rules(config, run_id)` / `platform_rules(platform, config, run_id)`**：按下面分项为每个场景声明 `完整名、子场景、记录类型、唯一行标志、必要字段与比较规则`。可用固定元组配合循环生成，先列键再读日志。`read_fields(block, rule)` 只读本块，短标签相同再按阶段拆分；取实际字段，不能命中 `expected_…` 或 `expected=(…)` 中的数字。端口、地址只比对应关系；`would_block/invalid_argument/operation_aborted` 取系统类别，Windows 分别 10035/10022/995，Linux 11/22/125。
  - **布局/同步/寿命**：D08 的 proxy、96 段与第 65 段；D10 原 12 例、前置 5 例按 ID 分列，正式 96 段、`recv-single`、`recv-empty`、两方向 proxy 各自定位，两接收组都要 `buffers_size=1` 和长度 4/0。C07 索引样本、32×3 及代理；S03 三组尝试 1/1/2 与 wait 首阻塞后成功，九次截断对照另列；A02 的 work-order；J07 ready 阴性/阳性；J08 发起自检和正常 31 个尾槽。J09 公共分支无输出时仅核进程和源码。
  - **token / 组合**：T05 awaitable/tuple/deferred，T06 tuple/redirect，T08 timer-win/read-win，T09 清理自检与 `&&`，T10 四场景 × 两模式，T11 success/cancel/destroy 各自的目标、释放和回调，销毁前后哨兵；G02 full/partial，G08 两种 configured 的 ADL、API 发起和完成、关联特征与取消类型；Q02 三组分别取 emit 前和最终，Q05 awaitable 与 strand。每种有样本名的自检按样本定位，汇总不抵样本。正式值依[原卡](README.md)核条数、错误、执行位置及适用的计数，例 `W:574–581` 挂起组即使显式 immediate 也在 io。
  - **测量**：FM01 非零基线与 unarmed-after、四种校准和异常退出，快照自检独列；FM03 三组 `32/33/32` 对 `zero_extra=1/0/1`；FM05 预投收齐 8，超时、异常、ready 前异常、ready 超时、早退分别核原卡判据和 `joined/exited`。有意触发的失败对照不能当正式成功收包。
  - **Windows 专项**：I06 五个样本、移交前和代理完成后；J07 销毁的 query 与离开作用域、J08 early-exit、J09 派发和重开各自的 query 与最终实值。J08、J09 各自块内的 `slot0-selfcheck` 按所属进程记，不能互借。按 [FX03-R4](07-delivery.md#fx03-r4) 核两配置宏探针、编译选项和 C4477。**Linux 专项**：R05 driver 自检及五组驱动/结果、R08 cancel/abandon，按 [FX04-R4](07-delivery.md#fx04-r4) 核 epoll 宏、两份 ELF 和符号。不得要求 Linux I06、Slot-0、J08 early-exit 或给 `L:359–363` 补造 J09 值。
  - **`consumer_rules(config)` / `read_consumer(run)`**：消费者两配置各核 `-DCONFIG`、`-P` 顺序、配置输出、16 个自检和分组后的真实值。按 `default-on/default-off/explicit-on/explicit-off` 切段，ON 3/3、OFF 0 注册未运行；每段 `consumer`、`consumer_header_only`、`consumer_separate` 的 C++20、宏、实现覆盖 0/0、0/0、1/1 及对应 artifact。自检的 `1/0` 拒绝例不能当真实段。Windows 核 `<cfg>/consumer*.exe`，Linux 看真实路径、构建类型，不从目录名推配置。
  - **状态边界**：Release 只在实际指定的子集上建规则，T03、G14 正例及 B02 禁后端测试的静默成功只用终态核 `status`，内部判定另记源码。`tests/CMakeLists.txt:260–291` B02 脚本内部指定 `--config Debug`，外层 Release 不证明子构建是 Release。`G14.reject_header_only_src` 另取 `header_only_src/build/{configure,build}.log`，要求配置成功、编译非零且诊断为 `mmsg/impl/src.hpp must not be included when ASIO_HEADER_ONLY is defined`。不为索引改旧夹具。
  - **验证与预期**：双平台规则各测一遍。分别把 `buffers_size` 改 2、用 `expected_n` 冒充 n、J08 自检挪给 J09、I06 五例缺一、R05 少 pending、消费者串配置或将 `1/0` 当 `1/1`、将 Start/命令当观测，均须拒绝。静默用例只产出状态且不拉低实际必需键数。按共同命令回归并交场景清单。

**[R5-53](13-fx06-r6.md#r5-53) · FE04-R5 BLOCK**：C++ 的 D10 判据已通过；`W:137–138` 和 `L:137–138` 每行同时有实值与期望。`F:1456–1463` 查整行，`UT:556–566` 同时改了两处，未证明只错实值会失败。`F:1510–1517,1547–1594,1701,1730–1758,1853–1883` 还有漏项、错分和仅核 rc 的情况。缺索引不等于对应操作未执行。

<a id="fe04-r6"></a>
- [ ] `FE04-R6` **P1 · 只补原卡范围内的实值、场景和平台证据** · 前置：[FE01-R6](#fe01-r6)、[FE03-R6](#fe03-r6) 的标量读取 · 仅两文件中的 `common_rules/platform_rules/consumer_rules`、对应读取、运行 ID 与单测。按以下四步串行，每步交一份“键 → 来源标志 → 判据 → 类型”的差异清单，不重写已合格规则。
  - **步骤 1 · D10**：只在 `recv-single/recv-empty` 两个正式行按 ` expected=` 分出实值侧，完整解析 `layout=(limit=1 offset=0 segments=1)`，实值侧 `buffers_size` 必须唯一且恰 1，长度 4/0，普通组 `addr_ok=1`。不要对所有行全局截断，D08、G08 和自检行的期望与实值可能交错。用 `replace("buffers_size=1","buffers_size=2",1)` 仅改首处，再分别删掉实值或仅改实际长度；期望保持正确，三种均须拒绝。两组正例和 17 个 D10 自检仍可逐一定位。
  - **步骤 2 · 共享缺项**：按 [FE04-R5](#fe04-r5) 的布局、寿命、token、组合、测量清单逐项与现有规则做差。`W:523–531` T05 三组分列，tuple 两个 ec、deferred 发起前 0/0、各回调 1；`:594,598,602–604` T11 目标释放、销毁 0 回调及前后哨兵；`:665–683` G08 两种 configured 各 ADL/发起/完成、A/B、executor/immediate、子槽和三种取消；`:844–865` Q02 每种 pre-emit 与最终以序号关联，`first_seq<floor<=new_seq`、首项已释放、仅一新目标、未发 b，最终 total `(ok,2)`、其余 `(aborted,1)`，各 emit 一次。`:462–470` FM01 比较前后四组计数、四个校准和异常退出；`:817–822` FM05 预投与五种受控退出分开。已有样本名按原卡逐项定位，例如 S03 同名样本再分判据、Q05 的 10 个自检；不要只取第一行。只在实际 Release 子集套用相应规则。
  - **步骤 3 · 平台**：`L:992` 的 R05 driver 是 `selfcheck`，`:993–1002` 五组驱动和结果才是正式操作，保留 R08。`W:363–368,379–384` 按所属 J08/J09 分开，保留 I06、J07–09 正式值。`_platform_run_list` 与规则统一采用[既定运行清单](11-fx06-r5.md#capture)：Windows 两配置各读七个实际宏、检查首遍构建无 C4477；Linux 必需 Debug 宏（epoll=1、默认 io_uring=0、reactive=1）及两个 Debug `elf-*`，不强求 Linux Release 探针。核 `readelf` 参数指向对应消费者，逐文件读 ELF64、AArch64、两种 UND 动态导入，不用 rc=0 代值。
  - **步骤 4 · 消费者**：`read_consumer` 先核 `-D` 和 `-P` 顺序、实际配置；将 `FX02 selfcheck` 的 16 个 ID 与期望、结果和对应原因单列，`W/Debug/consumer.log:37–38` 的 1/0 是拒绝例。正式段从各 `[组名] configure:` 开始，分四段再按目标完整名分组，核实际 C++20+、宏、源与编译覆盖 0/0、0/0、1/1、配置、artifact 和 ON 3/3 或 OFF 0。参考 `W/Release/consumer.log:60–107`、`L/Release/consumer.log:59–106`；不要从目录名推断 Ninja 配置。
  - **验证与预期**：每步按[共同命令](#contract)跑累计测试。分别去掉 tuple、destroy 主行、configured=1 或 partial 发射前行，改 unarmed-after 一个值；错标 R05、跨块借 J09、宏值反转或缺一个 ELF 导入；消费者只改一个配置/宏/覆盖数/路径、漏一个自检但汇总不动。每种只坏一处，必须指出具体键；对照双端正例和静默用例的状态边界。交付完整规则差异及运行 ID 给 FE05，不要求单卡先有新平台全量。

**[R6-53](14-fx06-r7.md#r6-53) · FE04-R6 BLOCK**。D10 实值、T05、T11、G08 两种 configured、FM01、平台探针与 Linux `.dynsym` 的修复保留。下面的漏记和错分发生在索引，不要求改变实际测试的输出。

<a id="fe04-r7"></a>
- [ ] `FE04-R7` **P1 · 定点补场景和消费者判据** · 前置：[FE01-R7](#fe01-r7)、[FE03-R7](#fe03-r7) · 仅 `F` 现有 `common_rules`、跨行检查、`consumer_rules/read_consumer` 及 `UT`。按以下三步验证。
  1. **G08 / FM05**：`F:2780–2794` 只取发射结果，漏 `W:671,673,675 L:651,653,655` 三个 `connected=1 child==parent=0`。按 total/partial/terminal 各加独立身份键，保留各自 emitted 和 raw。`F:2885–2906`、`WI:642–648 LI:652–658` 把五种受控退出列为 `actual-run`。`W:817–822` 仅 `pre-queued` 是正式收齐 8；timeout-sample、exception-sample、pre-ready-exception、ready-timeout、early-return 改为 `selfcheck`，原退出及 join 判据不动。验证只破坏子槽身份或错分任一对照，须定位到具体键。
  2. **Q02**：`W:844–855 L:824–835` 有 11 条具名自检和汇总，`WI:809–815 LI:787–793` 只有状态、三组前后结果。按这 11 个固定 ID 分列 `selfcheck`，逐条核 `ok/expected/result` 和 11/11，汇总不补漏。`F:2796–2817` 写死 1/2；改为同一 kind 内 `first_seq<floor<=new_seq`，最终首序号相等且 `second_seq==new_seq`，保留释放、活跃数、提交、未发 b 及最终结果。合法非连续序号也应过。用 `first_seq=3 floor=5 new_seq=7 second_seq=7` 作正例，再单改末值、漏一个样本但留汇总、借另一组结果，均拒绝。
  3. **消费者**：`F:3141–3162,3230–3235,3271–3285` 对宏、覆盖、路径、原因检查不足。`UT:914–928` 甚至把 `coverage=0/0 sources=1 compiled=1` 当正例。先修正对照和真实脚本参数，再按四段、完整目标名核每组的 `defines`，按宏名处理 `=0` 也算已定义；两个 header-only 目标禁止 separate，separate 必须定义。`impl_tu` 行的 `coverage`、`sources`、`compiled` 均对应 0/0 或 1/1，别混用 group 的源数量。按当前段 `-B`、配置和完整文件名核产物路径，Ninja 不硬加配置子目录。16 个自检分别核接受/拒绝与对应原因，如 `W/Debug/consumer.log:37–38` 的 `sources=1 compiled=0`，不能只找 `reason='`。逐一改宏、一个计数、路径后缀或原因，均须拒绝。
  - **交付**：每步按[共同验证](14-fx06-r7.md#capture)跑累计单测，列新增或改类的键及来源。原 R6 只有实际注册的 Release 子集，不给 Release 造 Debug 场景。

**2026-12-21 · FE04-R7 BLOCK（仅消费者，暂停）**

- **保留**：`W7:707,710,712`、`L7:717,720,722` 的三种 G08 子槽身份均为 `1/0`；FM05 正式收齐和受控退出已分开；Q02 的 11 条样本及汇总已拆分（`W7:855–866`、`L7:833–844`）。不重做这些场景。
- **问题与证据**：`F7:3589–3595,3822–3843` 对两个拒绝原因只查 `lists ` 或 `must not include `，换错目标或文件也可能通过；`UT7:1940–1944` 仅查原因非空。实际 `bad-malformed-json` 在 `W/Debug/consumer.log:54–58`、`L/Debug/consumer.log:54–57`，`W7/L7:599` 却都只保留 `54–54`。这是 JSONL 实值缺失，不是文本预览截短。
- **最小修法与复核条件**：按样本核目标、必要源文件和拒绝原因，传递完整文本及首尾物理行给 FE05，不能假定两端行数相同。以 `consumer.log:34,38,42` 和上述多行诊断为对照；仅换路径、错换原因、截掉末行均须命中该键。合法多行记录回读到结束引号，不吞下一条汇总。期望字段由 [FE05-R7](#fe05-r7) 负责。

<a id="fe05-r5"></a>
## FE05-R5 · 必需键对账、反向回读与错误出口

- [ ] `FE05-R5` **P1 · 接通 build/verify，阻止缺项或串证据签收** · 前置：[FE02-R5](#fe02-r5)、[FE03-R5](#fe03-r5)、[FE04-R5](#fe04-r5)。不新增测试场景，不改采集原件。
  - **问题与证据**：`build/gen_r4_win_index.py:62–83,273–298,322–325` 和 `build/gen_r4_linux_index.py:40–55,165–207,254–266` 可能漏掉未命中项、写死 rc 和 PASS，再用抄出的文本验证同一行。即使重复实现汇总指向缺失进程，也会通过。
  - **`required_keys(platform)`**：先由[固定运行清单](11-fx06-r5.md#capture)、各卡规则及 `-N` 名单建立预期。检查清单非空、总数和平台特有名；将 `-N` 与对应 `-V` 的完整名称、编号、次数逐项对账，Release 和重复子集按指定名字独立核实。不允许从待验索引、实测行或已有文件名反推样本、重复次数及配置。重复的规则本身也算错。
  - **`collect_observations(runs)` / `compare(required, observed)`**：先保留每个键的所有候选及原始位置，再比较覆盖和基数；禁止先装进单值字典覆盖重复项。核 rc、终态、位置、类型与值。实值判错不得降格为缺项。未识别的普通编译输出不计错；受管范围内多出的样本、场景、重复运行或索引键必须报告。
  - **`build_index`**：仅在全套证据满足时写新 `<I>/INDEX.jsonl` 明细和 `INDEX.txt` 摘要，按键稳定排序；共同身份、原始路径/行段、块编号、命令、rc、未截断预期和实际值必须可追溯。按平台/配置/运行/类型统计 `required, found, missing, duplicate, unexpected, misplaced, wrong_value, bad_source`。失败时也输出缺口及具体键，非零退出，不留可当成 PASS 的摘要。
  - **`verify_index`**：新进程只读。重新从规则建预期、验清单与原始文件摘要、打开命令记录和对应原文。从原始块重新确定完整名、参数、区间，按索引的实际行段和场景重新解析该值，重新计算判定，再对账所有键。不能只检查 `actual in line`、比对自身输出或在 verify 内重建并覆盖待验索引。记录采集工具与当前回读工具各自摘要，若仅回读工具升级，交接必须给原版本、原因和新旧摘要，不能改旧命令记录。
  - **验证与预期**：用临时目录的小型固定规则集做正常写出和只读回读，测试入口直接传规则，正式 CLI 不提供跳过检查的开关。分别删一键、同数重复替换、造额外键、改 rc 或日志摘要、把 `selfcheck` 改 `actual-run`、改实际值或预期、将 duplicate 的同文定位换成 missing、交换 G13 版本、漏一次 Q06 join，要求对应计数增加且非零退出。正例 `found=required>0` 且所有错误计数为 0，回读不修改任何输入。按共同命令回归。此卡只交工具与自检证据；实机全量验收交 [FX03-R5](07-delivery.md#fx03-r5) 和 [FX04-R5](07-delivery.md#fx04-r5)。

**[R5-53](13-fx06-r6.md#r5-53) · FE05-R5 BLOCK**：独立执行 `verify` 两端均 rc=0（1041/1041、1000/1000），但 `W/idx/INDEX.jsonl:7` 的轨迹截在 `…,896,91`，原件 `W/Debug/Q06-01.log:27` 至 1500。此为实际错漏。下列单字段改坏仍可能通过是静态推演，复核者未改原件。

<a id="fe05-r6"></a>
- [ ] `FE05-R6` **P1 · 完整写出、分类对账、独立只读回读** · 前置：[FE02-R6](#fe02-r6)、[FE03-R6](#fe03-r6)、[FE04-R6](#fe04-r6) · 仅共同两文件的汇总、回读与回归，不新增场景。
  - **问题与证据**：`F:1908,2017,2187,2209,2223,2257,2340` 先去重或截断；`:2386–2419` 错位和来源错误只初始化，错误还可能被当成缺项。`:2050,2477–2482,2530–2556,2598–2605` 对采集摘要只验非空，回读漏 `expected/verdict/command_record/tool_sha256` 和部分错误出口；`UT:788–808` 空目录失败不能证明有效索引坏一处会被拒绝。
  - **步骤 1 · 对账**：`required_keys` 从固定运行及前卡规则生成，插入前拒绝重复定义；对账前用多值集合保留全部实际位置。`collect_observations` 和 `compare` 共用错误分类：本应有而无 `missing`、同键多次 `duplicate`、额外受管键 `unexpected`、错进程/行段/阶段 `misplaced`、实值或判定错误 `wrong_value`、命令/摘要/原件不可信 `bad_source`。已定位但值错不能只报 missing。正常编译杂项不算额外键。`build` 和 `verify` 均纳入六类计数及非零出口，按平台/配置/运行/类型给统计。不从旧总数倒推覆盖率。
  - **步骤 2 · 记录**：清除采集到 `Observation` 和 JSON 明细之间的截断，长轨迹、签名和多行样本完整保留；仅展示摘要可缩写。把期望从规则传入，不用泛称或实值自填。保存原卡身份、块编号和区间、命令记录、外层 rc、阶段来源与子 rc。`capture` 时与本次回读的工具 SHA 各自记录；默认同一份。仅回读升级时凭冻结目录内另存的原采集清单和变更记录核对两份实际摘要，不能接受任意非空串或改写旧元数据。
  - **步骤 3 · 回读**：`cmd_verify` 不写文件。从规则、原件和 FE01–04 的分块、解析函数重算每键的来源、完整值和判定，与每条 JSON 的键、候选、工具、类型、来源、区间、命令、rc、期望、实值、判定逐字段比较；不能只查子串。名单、状态、阶段分别追到对应的实际记录。先验基数再转单值字典，失败报告具体键和原始坐标，拒绝缺字段或空集合。
  - **验证与预期**：在 `UT` 用 `tempfile` 和小型固定规则调用正式写出/回读函数，先保存一份能通过的完整对照，包含两个汇总同文但行号不同的 X04 块、长于 240 字的轨迹和一个子阶段。每次从干净副本只改一项：删、重复、额外、错块、错 SHA、错值分别触发六类错误；再单独改 `expected`、`verdict`、命令记录、工具摘要、类型、rc、轨迹末尾或行号，各须非零且报对键。合法工具换版可追溯，未知版本拒绝。回读前后文件摘要相等。按[单卡自检](13-fx06-r6.md#capture)交接；不向正式 CLI 添加跳过选项。全量由两个平台卡执行，修复者不得自签。

**[R6-53](14-fx06-r7.md#r6-53) · FE05-R6 BLOCK**。`WI:17 LI:17` 已保留至 1500 的完整 422 字符轨迹，双端旧索引均可读。不能从 30/30 工具自检推断有效索引损坏一定被拒绝。此卡是回读修复的最终交付点。

<a id="fe05-r7"></a>
- [ ] `FE05-R7` **P1 · 用真实回读验证索引内容、来源与错误统计** · 前置：[FE02-R7](#fe02-r7)、[FE03-R7](#fe03-r7)、[FE04-R7](#fe04-r7) · 仅 `F` 和 `UT`。分三步，第一次先完成一个可成功回读的最小对照。
  1. **先接通测试**：`UT:1036–1066` 仅回读不存在的 `nope`；`:1067–1090` 的 `test_verify_detects_tampered_index` 只读未修改的正确字段；`:1093–1113` 只测空目录。用临时目录和固定小规则，复用正式解析、`build_index`、`verify_index` 与错误出口。可在测试内替换规则清单和所需运行集合，不能替换待验索引、比较函数或回读结果。含两个同文异行 X04 汇总、一个真实格式子阶段、同行拆键及长轨迹。先证明正确副本回读成功，再从它复制、改写一个 JSON 字段、关闭文件、实际调用回读；记录返回值、类别和键。用上下文管理器关闭测试文件。不得新增 CLI 豁免参数。
  2. **来源和期望**：`F:123–134,362,4164–4178` 将两角色放入同一允许集合，再用待验记录的摘要构造预期。在 `cmd_build/cmd_verify` 分别从实际清单计算采集和回读摘要。换版时核保留的 `tool-sha256.capture.txt` 与 `tool-capture-sha256.txt` 相符，`cmd.json` 只能是采集版，索引 `tool_sha256` 只能是当前 `--tools` 版；同版时两者相同。`F:3845,3868,3898,3963` 等处从规则传具体期望，不能只填 `pressure send.trace` 等名称。`_make_obs/_record_dict` 与回读逐字段对齐 FE02 的阶段命令、文件、行段、子 rc、外层关联和 FE03 同行片段。阶段原文按阶段坐标重读，不用外层行号代替。
  3. **分类并实际拒绝**：`F:4134–4139,4180–4190,4232–4244` 将索引错误留在 `bad`，六类统计仍可能全零。把索引自身的问题也纳入同一统计和非零出口。各用干净副本只做一件事：删键→`missing`、重复→`duplicate`、加未知键→`unexpected`、改成另一进程的同文行或错阶段→`misplaced`、改预期/实值/判定→`wrong_value`、改摘要或不可信命令→`bad_source`。再单测旧采集摘要冒充索引摘要、采集清单内容不符、类型、rc、阶段命令、轨迹末尾、行号等。逐项检查对应键及原因，不能靠另一缺项或任意异常过关。
  - **预期与交付**：正常回读 `found=required>0`、六类全零；错误对照必须实际进入验证、对应统计增加且失败，命令出口非零；验证前后被读文件摘要不变。按[共同验证](14-fx06-r7.md#capture)交接累计单测、两版清单和换版说明。双端原件复用交 FX03/04，不把跑全量产品测试设为本卡前置。

**2026-12-21 · FE05-R7 BLOCK（暂停）**

- **保留**：`F7:4934–4976,5044–5051` 已比较回读工具摘要、索引字段并将索引错误计入六类。`UT7:2146–2252` 确有改写副本后调用 `verify_index` 的用例，不再按 R6 的“未实际改写”退回。
- **期望字段**：`F7:3678–3682,4709–4716` 的规则表不含消费者自检，缺省把 `sub` 当 `expected`。两端各 32 条（两配置 × 16）受影响。`W7/L7:604` 的 `expected` 是 `selfcheck.bad-separate-listed-not-compiled`，不是应拒绝及 `sources=1 compiled=0`。应从独立规则取判值和原因，缺规则报错，使用 FE04 传入的完整行段；逐项确认样本名不再代替期望，单改期望须报 `wrong_value`。
- **回读自检**：`UT7:2095–2169,2210–2227,2271–2331` 的四键自建采集器没有索引 `LONG` 或同行片段，错位仅加一行或换文件；子阶段直接组装观测；“旧采集摘要”传的是候选摘要 `self.csha`，验证时两工具摘要相同。`:2364–2383` 的 CLI 非零只覆盖空目录。应仅缩小运行集合与规则，用正式解析生成正确副本，再分别错换另一块同文汇总、同行片段、长轨迹末值、阶段坐标或命令、真实旧采集摘要。合法回读须成功；各坏副本须命中具体键、对应类别及非零出口，不得由其他缺项代替。
- **文件关闭**：`UT7:2154,2323` 裸 `open(...).read()` 在 `E7/FE05/unittest-win.log:240,283` 和 `E7/FX04/r7-fe-unittest-linux.log:239,282` 均有 `ResourceWarning`。本卡涉及的读取改用上下文管理器，关闭后再回读，复核这些位置无未关闭文件警告。工具单测 67 项 OK 不覆盖上述缺口。
