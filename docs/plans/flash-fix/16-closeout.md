# FC · 产品验收后的工程整理与纪律复核（2026-12-22）

<a id="dispatch"></a>
## 派发与边界

这是[历史 FD 整理](15-discipline.md#results)之后的新清单。候选 F 的 [FX06-FINAL PASS](../flash-final.md#r4-decision) 和 [FX07 记录](../flash-final.md#fx07)保留。四项例外不延续，不重启 FE、FD 或产品验收。Android 运行仍为 `NOT-RUN`。

> **当前状态：FC01–06 本机已完成，禁止重做删除。** 需要 Flash 继续时，只读执行 FC07、FC08，报告后停。FC09 未授权。

- **A · 只读基线**：[FC01](#fc01) → [FC02](#fc02)。先查输入及受保护的原件。
- **B · 本机定点整改**：[FC03](#fc03) → [FC04](#fc04) → [FC05](#fc05)。两份缓存、四份调试草稿；只改指定忽略规则、纪律和文档。没有其他删除授权。
- **C · 复验**：[FC06](#fc06)。复核前后差异、预设和证据。以[本轮交接](#result)为准，已完成卡不再派发。
- **D · 旧资料处置**：如需继续整理，给 Flash 只派 [FC07](#fc07) → [FC08](#fc08)，均只读，交接即停。[FC09](#fc09) 须用户另批精确清单；无批准就原位保留。D 不影响产品验收。

每卡先读 [CLAUDE.md](../../../CLAUDE.md)。以下相对路径从仓库根算。只用文件工具和单条原生命令，一条一结果；不运行待查脚本、不写辅助脚本或临时报告、不用管道重新判分。目录名、忽略状态、文件扩展名均不是删除依据。路径变动、用途不明、链接、摘要不符、疑似在用或发生意外失败，立即停止相关处置，保留原件并报告。禁止批量删目录、通配删除、`git clean`、重置、暂存、提交、发布。

<a id="fc01"></a>
### [x] FC01 · 锁定工作树与产品边界

- **前置 / 问题**：无。仓库尚无根提交，大量文件未跟踪，`git diff` 看不见大部分源码和忽略区。不能按“未跟踪即垃圾”处理。
- **证据与动作**：查 `git status --short --branch --ignored=matching`、`git ls-files --stage`、`git ls-files --others --exclude-standard -- tools`。另查 `build/` 和 `tools/` 的真实内容、项目已知的 `E:/tmp/` 目录。已有 `.gitmodules`、主计划的意向添加和 `third_party/asio` gitlink 保持原状。
- **验证 / 预期**：`E:/tmp/fr4-ev/RECORD.txt:30–31` 只冻结根 `CMakeLists.txt`、`CMakePresets.json`、`include/`、`tests/`、`third_party/asio/include/`。按 [FC06](#fc06) 核对这五项；`git -C third_party/asio rev-parse HEAD` 为 `8806a6803cde7054c3049d3666d3ec36786568c5`，子模块工作树干净。五项之外的工程修改不得夹带受测文件。

<a id="fc02"></a>
### [x] FC02 · 区分原始输出、记录、历史工具和临时文件

- **前置**：FC01。只读。`E:/tmp/` 是当前证据的实际落点，不是可清空的缓存。`build/` 同时包含可再生成的构建树、失败现场和旧验收原件。
- **核对 F**：本机 `E:/tmp/fr4-frozen/candidate.tar` 的 SHA-256 必须为 `195560263cedde8e92237cdb347f58a5be864a49a0418415c92622a78c83b29b`。保存 `fr4-frozen/`、`fr4-ev/`、`fr4-win-ev/`、`fr4-android-ev/`、两棵 `fr4-*-src/` 及误落旧轮的 `fr3-ev/fa10c-r3-candidate.sha256`。远端 `/root/fr4-candidate.tar`、`/root/fr4-final/` 原位保留。本机回传摘要只证明当时状态。
- **核对 TXT**：本机三个 `fr4` 证据目录共 11 份 `.txt`。`fr4-ev/RECORD.txt` 是命令与 rc 台账，非测试输出；其第 75、84、88–95 行分别对应 Linux `readelf`、Android `readelf`、4 份 `nm` 和 4 份摘要输出。它们是 10 份命令原件，不是 10 次额外测试。生成树内的 `CMakeCache.txt` 等另计。
- **核对旧资料**：`build/r7-frozen/TOOL-HISTORY.txt:18–22` 定义两个 FE 文件。根 `tools/`、`build/r7-frozen/tools/`、`build/r7-linux-delivery/f7/tools/` 下每一对用 `cmake -E sha256sum` 同 `build/r7-frozen/tool-sha256.txt` 对照。`build/r7-work/` 保留两份清单和五组 `INDEX.txt` / `INDEX.jsonl`。不以 FE 输出作产品判据。
- **预期**：本机 F 摘要匹配；6 份工具文件逐项对应，12 份 R7 工作证据在原位。记录关键文件前后摘要，不能依靠数量或目录名代替内容核对。旧轮、失败现场和外部目录均不在 B 的删除清单。

<a id="fc03"></a>
### [x] FC03 · 清除两份可再生字节码，避免误入首次提交

- **前置 / 证据**：FC02。`E:/tmp/fr4-ev/fa01-git-status.log:96–99` 和开工时 `git ls-files --others --exclude-standard -- tools` 都列出两份未忽略的 `.pyc` 和两份正式 `.py`。缓存早于 FX07，不是新增 Python 驱动。
- **范围 / 动作**：只给根 `.gitignore` 增加 `/tools/__pycache__/*.pyc`。按下方相对路径与 SHA-256 核实为未跟踪普通文件，再用文件工具逐个删除；不删目录或 `.py`，不处理外部副本。

```text
427ae27cf2ecd3d13555f613f0ef99337ae90c8e721b29a31158ea77ada56a07  tools/__pycache__/fx_evidence.cpython-314.pyc
32fe2c75585b5be8d04d86e2e1017d6b2d2c1ab2b92aaeb6dcc1978ccd1af9e3  tools/__pycache__/test_fx_evidence.cpython-314.pyc
```

- **验证 / 预期**：文件工具确认两项在磁盘上消失；另查 Git 忽略区，不能仅靠新增规则隐去。用下列命令测试路径，不创建样本。前两项命中新规则，后四项均不命中；两份 `.py` 内容不变。

```sh
git check-ignore -v --non-matching --no-index tools/__pycache__/fx_evidence.cpython-314.pyc tools/__pycache__/test_fx_evidence.cpython-314.pyc tools/fx_evidence.py tools/test_fx_evidence.py tools/__pycache__/keep.md tools/demo.pyc
git ls-files --others --ignored --exclude-standard -- tools
```

<a id="fc04"></a>
### [x] FC04 · 删除四份脱离正式入口的 FX01 调试草稿

- **前置 / 问题**：FC03。`build/` 根有两份符号/正则调试用例、一个两行的自检入口及其旧函数片段。它们不是 CMake 自动生成文件，也不是现用负例夹具。禁止执行。
- **证据**：只有 `fx01_dbg.cmake` 与 `fx01_r3a_test.cmake` 引用同目录片段。与 `build/r3-win-debug/tests/compile_fail_jobs/run_common.cmake` 对照，`git diff --no-index --numstat` 从旧片段到旧生成夹具为 `128 0`，预期有差异 `rc=1`，旧实现仍保留。现行 `tests/CMakeLists.txt:256–257` 从 `tests/cmake/run_common.cmake` 复制；两个 X04 入口各调用 `fx01_self_check()`。正式入口和原件清单没有引用这四份散件。
- **动作**：逐项核实普通文件、路径、未跟踪和摘要，只允许按下列顺序逐个删除。旧版夹具、现役源码、所有日志保留。

```text
7abf58a1dc55bbf202247faca430eb828935888cca3d79a907174ebc3a8e9c47  build/fx01_dbg.cmake
49ae74101dad3dcded39cdaba56089a23d087451337cbe7244528f5b7f857faa  build/fx01_dbg2.cmake
b6963a637f879f54faf9e22e813ef148caf5b9ac09645d1d034293fa9a9148b9  build/fx01_r3a_test.cmake
03837add07b9f1a1d83d7e03f4d8de9b99f2cbe2b36eef96889b9a27a675d286  build/fx01_r3a_block.cmake
```

- **验证 / 预期**：`git ls-files --others --ignored --exclude-standard -- ':(glob)build/fx01*.cmake'` 无输出，文件工具再查根目录。旧 R3 夹具和现行 `run_common.cmake` 分别仍为 `6c9c5ff054a9…`、`d0c893fe8bef…`。`build/fx06-fl04-t11.cpp` 不在清单，与 `tests/tokens.cpp` 非同一版本，不能按重复文件处理。

<a id="fc05"></a>
### [x] FC05 · 明确检查命令、输出和首错纪律，补回文档导航

- **前置 / 证据**：FC04。[FA10-C](../flash-final.md#fa10-c-handoff) 曾发生写入旧目录、管道丢失独立 rc、偏离指定命令、清理首错后重试。上轮 FX07 的文字已对齐，但四处原定的页内或相对链接只有纯文本。
- **动作**：补 `CLAUDE.md` 的日常规则：检查允许到哪里、何时可写 TXT、怎样避免混轮、首错如何停、如何核实清理。执行入口第 7 行、主计划“边界”和 M4 第 9 项、`flash-final.md` 的 FA10-C 裁决分别补到 `fx07`、`fa10-c-handoff`、`current-status-2026-12-22`、`fx07`。在主计划和修复计划入口链接本页。
- **验证 / 预期**：相对路径和锚点存在；不把过往例外变成常规权限，不改原始结论、失败和旧勾选，不另建纪律副本、脚本或日志。

<a id="fc06"></a>
### [x] FC06 · 只对实际变化复验

- **前置**：FC05。先后分别核 FC01、FC02、FC03、FC04 的对象，检查新增文件、实际消失的路径、索引与保留原件。无根提交时须直接检查未跟踪文档，不能只跑 `git diff --check`。
- **五项比对**：在仓库根分别执行，以下 `E:/tmp/fr4-win-src` 是候选 F 原受测解包树，不在其中运行构建。五条均须 `rc=0`。再核 F 包与台账摘要。

```sh
cmake -E compare_files CMakeLists.txt E:/tmp/fr4-win-src/CMakeLists.txt
cmake -E compare_files CMakePresets.json E:/tmp/fr4-win-src/CMakePresets.json
git -c core.autocrlf=false -c core.safecrlf=false diff --no-index --quiet --no-ext-diff --no-textconv -- include E:/tmp/fr4-win-src/include
git -c core.autocrlf=false -c core.safecrlf=false diff --no-index --quiet --no-ext-diff --no-textconv -- tests E:/tmp/fr4-win-src/tests
git -c core.autocrlf=false -c core.safecrlf=false diff --no-index --quiet --no-ext-diff --no-textconv -- third_party/asio/include E:/tmp/fr4-win-src/third_party/asio/include
cmake -E sha256sum E:/tmp/fr4-frozen/candidate.tar E:/tmp/fr4-ev/RECORD.txt
```

- **本卡验证**：`cmake --list-presets`、`cmake --build --list-presets` 各列 `default/debug/release`；`ctest --list-presets` 另有 `smoke/negative/stress`。只核入口可读性，绝不计为测试运行。此次不接管 `build/native/`。
- **何时需要跑测**：文档、忽略规则、非输入草稿清理，且上述检查无差异，不触发产品重跑。若输入有差异，先停报路径，不复用 F 签收；获准修复后按[统一命令](../flash-build.md#commands)在干净工程内验证相关用例，夹具变更至少核 `negative -V` 的失败阶段与诊断，消费者变更核双配置 `mmsg_check_consumers`。需要新产品结论时另按[完整合同](../flash-final.md#contract)冻结、三端复验、独立复审。单纯缺失历史记录不能靠新跑补造。

<a id="fc07"></a>
### [ ] FC07 · 只读复核历史脚本与对照副本

- **前置 / 问题**：FC06，另派本卡。不要重复 B。旧 FD 只删过 13 份编辑脚本及备份，不是“所有旧脚本都可删”。本次 `build/` 内另见 26 份 `.sh/.cmd/.bat` 以及 9 份 CM 前置内容副本。
- **顺序**：从根目录执行 `git ls-files --others --ignored --exclude-standard -- 'build/*.sh' 'build/*.cmd' 'build/*.bat' 'build/*.before*'`。逐组核引用，括号内的文件组合只用于阅读，不是通配删除指令。
  1. `build/capture_{win,linux}_r{5,6}.sh` 4 份：对照各自 `ROOT`、`*.cmd.json` 和探针源码，标出是否含有无法从日志恢复的命令或内嵌源码。
  2. `build/cm-evidence/CM07/run_cm07.sh`、`build/cm-evidence/CM08/run_cm08_remote.sh` 2 份：对照 CM07 的 `summary.txt` 和 CM08 的 `remote-fetched/summary.txt`，区分历史执行原件与日常预设。
  3. `build/r{3,3b,4,5,6}-android-evidence/run_compiles.sh`、R6 同目录 `run_all.sh` 共 6 份：查每轮编译日志及命令、参数和 rc 是否另存。不要调用 NDK。
  4. `build/fx03-probe/` 两份 `.bat`，`fx06-probe/` 和 R2/R3/R4 的 `probe/` 各一份 `run.cmd`，R5/R6 的 `probe/` 各四份 `.cmd`，共 14 份。核 `argv` 与原件清单，不能仅查脚本名。
  5. CM01、CM01A 各一份 `CMakePresets.before.json` 查同目录 `.before.sha256`；CM03–06 分别 2、2、1、1 份查各自 `before.sha256`。**CM02 没有 `before.sha256`**，其 `CMakeLists.before-cm02.txt` 对应 `build/r6-frozen/candidate-sha256.txt:25` 的 `tests/CMakeLists.txt`（`d315b4cf751c…`），`generated-before.sha256` 只覆盖另外四份生成夹具。9 份内容的摘要本轮已核匹配；本卡判断原始上下文能否替代，不能据此删除。
- **必须保留的对照**：`build/r7-work/win-originals-before.sha256:740–741,748–749` 列出 R6 四个探针命令，`build/r6-win-evidence/Debug/probe-compile.cmd.json:2–6` 直接使用其一。CM07/08 的 `summary.txt` 仅记录别名及 rc，不能代替驱动中的完整参数。T11 旧片段 `6305d5f66e4c…` 的销毁组描述符寿命不同；原件未定位前保留。
- **预期交接**：只在回复列“路径 / 被谁引用或为何仍有用 / 保留、可替代或待确认 / 原件位置”。对照清单差异单列；禁止执行、改名、搬动或删除。不能把“搜不到引用”当唯一删除理由。

<a id="fc08"></a>
### [ ] FC08 · 只读划分项目临时区与旧工作副本

- **前置 / 范围**：FC07。只查本机与本项目有关的目录。已知 `E:/tmp/` 有 `mmsg-cm01a-win`、`mmsg-cm06a-win`、`mmsg-cm07`、`mmsg-cm07-default`、`mmsg-r6-snapshot` 五份副本，各自可见两份字节码；不能把仓库缓存清单套到快照。FA、FR2 至 FR4 的冻结包、源树、日志和失败记录均按[原合同](../flash-final.md#evidence)保护。
- **动作**：先分别查两个 CM 追补副本，再查 CM07 双副本，最后查 R6 快照。按来源卡查是否受过整树比对、是否唯一保存失败复现或受测输入、是否包含其他人的改动。将 `E:/tmp/mmsg-cm01a-src.tar.gz`、`mmsg-cm06a-src.tar.gz`、`mmsg-cm08-src.tar.gz` 分别对回来源，不能假设压缩包等于解包后整棵树。只读查目录、清单和摘要，不解包、不重新打包。核 README、原卡中的本机路径能否继续读取。未授权不跨到其他项目或远端。
- **验收**：交接确切路径、对应卡、保留原因、拟释放范围、可恢复依据与未核项；不向 `tmp` 另写盘点文本。没有安全候选就明确报 0，并停止。不要为“清零”移动证据或重写历史路径。

<a id="fc09"></a>
### [ ] FC09 · 仅按用户批准的清单归档或释放空间（未授权）

- **前置**：FC07、FC08 的只读清单及用户明确选择。没有指定源、目标、保留期限和可删项时，不执行。此卡不授权删除原始验收或失败证据。
- **动作与验证**：先核路径归属、在用状态、链接和摘要。需归档时只用批准的目标，先复制、逐项核内容与可读性，再补充路径映射并独立确认。复制成功不是删除许可。另批可删的可再生文件才逐项删除，首错即停。再按 FC06 核实受保护对象，报告实际差集和未动项。远端须另行明确授权。
- **预期**：清单外删除 0，未核实的资料仍可追溯；未授权标 `NOT-RUN`，不能宣称磁盘清空或已跨机备份。

<a id="result"></a>
## 本轮交接

**2026-12-22 · Windows x64，`E:/Code/mmsg_on_asio`**。本轮为工程维护，命令输出在本次交接中核对，未新增临时脚本、备份、台账或测试日志。没有提交、发布或重冻。

- **FC01–02 完成**：仓库无根提交，索引三项保持原状。`cmake -E sha256sum` 核本机候选与 F 一致，台账前后均为 `6f90de347bd93335175d1279aa1765fb09ff42dbd2468c99df645cbdbbc5ff10`。三处 FE 工具 6/6 匹配；R7 工作区 12 份原件仍在，两个 `win-originals-*.sha256` 摘要相同。11 份 TXT 均保留。
- **FC03–04 完成**：清理前按两卡清单核 SHA-256，6 项均为 Git 普通文件模式 `100644`（与 `/dev/null` 比对预期 `rc=1`）。文件工具按全路径删除 2+4 项，原已缺失 0。FC03 两个 Git 检查分别 `rc=0`，仅两个正例命中，忽略区 `tools/` 文件为 0；FC04 查询 `rc=0`，四项残留 0。旧 R3、现行夹具、T11 原片段和 R6 四个命令的前后摘要未变。
- **FC05–06 完成**：补三条常驻纪律、四处链接及本页入口。`git diff --check` 返回 0，另查未跟踪文档的锚点、冲突标记和行尾。FC06 所列 5 项输入比对及摘要命令分别 `rc=0`。预设列举分别 `rc=0`，配置 3、构建 3、测试 6，符合预期。未修改受测输入，配置、编译、CTest 实跑、FE 均 `NOT-RUN`。不把旧测试结果计作此次复验。
- **未核项**：远端只读摘要请求在执行前受限，未取得新 rc，未写入远端。仅查本机 `E:/tmp/fr4-ev/fa05-linux-check.log` 和 `fa10-linux-candidate.sha256`，两份历史回传均与 F 一致，不证明远端当前状态。未逐文件重验全部历史树。FC07–08 待派，FC09 未授权；未搬移或清除任何历史目录。
