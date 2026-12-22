# FA · mmsg_on_asio 最终产品验收

<a id="dispatch"></a>
## 2026-12-22 · 候选 F：FX06-FINAL PASS，FX07 已授权并记录

**[独立复核最终判定](#r4-decision)**：用户已接受 [FA10-C 四项交接偏差](#fa10-c-handoff)为候选 F 的一次性例外。保留[原复审和证据](#r4-review)，不改写历史失败，不放宽后续任务纪律。Android 编译链接通过，运行 NOT-RUN。用户已另行明确授权 [FX07](#fx07)，本轮只完成最终文档收尾，未改代码、未重建、未补跑、未重冻、未提交或发布。

**给 Flash**：本轮已结束，无待执行卡。不重复交接、不新增记录文件、不清理原件、不重冻或补跑。下文历史派发和复选框不授权重做。

<a id="r4-review"></a>
### FINAL-R4 独立只读复审 · 2026-12-22 · 原判 BLOCK，例外裁决后 PASS

**候选与范围**：`E:/tmp/fr4-frozen/candidate.tar` 和 `yukin-kunpeng:/root/fr4-candidate.tar` 的 SHA-256 均为 `195560263cedde8e92237cdb347f58a5be864a49a0418415c92622a78c83b29b`，清单 695 文件、41 目录。Asio 1.38.2，`8806a6803cde7054c3049d3666d3ec36786568c5`。相对 [R3](#r3-review) 只改四个测试文件五个函数（+83/−33），见 `E:/tmp/fr4-ev/fa01-precompare-4-tests.diff`。生产、Asio、构建未变。FA10 的 20 项输入比对各有独立记录、输出和 rc=0；复审另查 Linux `tar --compare` rc=1，736 项均为访问模式差异，未见内容差异。比对结果与命令合规性分开判定。

**原件**：下文及五张 FA4 卡尾的 W=`E:/tmp/fr4-win-ev/`，L=`yukin-kunpeng:/root/fr4-final/E/`，A=`E:/tmp/fr4-android-ev/`，E=`E:/tmp/fr4-ev/`。W/L 数字为 `debug-full.log` 行号；五张诊断卡的 `release-full.log` 同行也已核对。`E/RECORD.txt:30–124` 记录冻结、受测路径、命令与退出码。以下是对同次原件的复核，未重新构建、跑测或变异。

- **FA01–09 受测结果 PASS**：12 月 21 日（UTC+8）Windows 21:18–21:34 → Linux 21:34–21:42 → Android 21:42–21:44。Windows x64 IOCP / MSVC 19.44 两配置各 106/106，Linux AArch64 epoll / GCC 12.3.1 两配置各 105/105；四次全量 CTest rc=0，JUnit 共 422 项，失败、跳过、禁用均为 0。两端 `debug-stress.log` 各 Q06×20、Q08×20，逐次收齐 1500、2048，合计 80/80。
- **消费者与负例 PASS**：W 两份 `*-consumers.log` 和 `E/fa07-*-consumers.log` 各见自检 16/16，两组 ON 各 3/3、两组 OFF 各 0 项（非运行）。B02、G14 命中后端与 header-only 编译诊断；X04 两端均核缺失、重复实现的链接诊断及单份 `consumer ok`。`E/fa07-readelf.txt:68,133,293,388` 两份 AArch64 EXEC 均导入 `sendmmsg/recvmmsg@GLIBC_2.17`。
- **Android compile+link PASS / run NOT-RUN**：NDK r28c、arm64-v8a、API 24，`A/fa08-readelf.txt:78–79,200–201` 两份 AArch64 DYN 均导入 `sendmmsg/recvmmsg@LIBC`。两版 G13、D10、C07 四对象和六份产物摘要一致，`E/RECORD.txt:88–95` 为四次符号检查、四次对象摘要，各 rc=0。不沿用旧候选设备成绩。
- **诊断 5/5 PASS，实测 18/18 个配置位置**：[J03](execution/08-acceptance.md#j03-fa4)、[G11](execution/07-algorithms.md#g11-fa4)、[C05](execution/06-connected.md#c05-fa4)、[I07](execution/05-iocp.md#i07-fa4)、[G04](execution/07-algorithms.md#g04-fa4)。Windows 每配置 5 项，Linux 每配置 4 项。实值、静态错误样本和非零出口见各卡尾。**显示裁决**：原卡的 `data`、`tag`、`queu`、`pend` 指报文字节，未规定日志字面量；按长度逐字节显示时允许逗号。原始缓冲比较、NUL 及后续内容保留才是判据。无需统一 G05、J03、J04 旧格式。
- **[17 类反例](#checks) 17/17 PASS**：按原序 ① W397、455；② W454、500–502；③ W102、135、454；④ W138–139、455；⑤ W739、752–783、788、801–832；⑥ W594–601；⑦ W256；⑧ W365、617–619、L1048；⑨ W364–365、396–397 及 `win_iocp_mmsg_service.hpp:70–73`；⑩ W399；⑪ W699–704；⑫ W857、879–888、L860–868（Q01 只记录进程，另核 `tests/composed_loopback.cpp:272,349–350` 非零出口）；⑬ W636–637；⑭ W478–484、500–502；⑮ W935、942；⑯ W968；⑰ W1191–1192、1293、L1191–1192、1316。**自检另列**：错序 W936–937、949，深度 W969–970，X04 W1188、1290 各 80/80。错误字节、错 flags、首错计数为静态推演。
- **初次判定 FX06-FINAL BLOCK**：仅退 [FA10-C 四项交接偏差](#fa10-c-handoff)。当时例外尚未批准，运行通过不等于整轮通过。

<a id="r4-decision"></a>
### 2026-12-22 · 候选 F 的一次性例外与独立总判定

用户明确接受 `E:/tmp/fr4-ev/RECORD.txt:5,55,108–109,123–124` 所涉四项例外：基线摘要落入旧目录、计数管道缺独立退出码、Linux 两个文件的比对命令偏离约定、清理首次失败后重试且记录不完整。保留原命令、缺项及首次清理 `rc=1`，不补造记录，不把偏差记成合规。

**独立复核者判定：FX06-FINAL PASS。** 本地与 Linux 保留包再次执行 `cmake -E sha256sum` 均 rc=0，摘要与[上述候选 F](#r4-review)一致。依据同次实测、5/5 诊断卡、17/17 类反例和已批准的例外，原唯一阻塞解除。未重冻、未补跑。例外仅限该摘要的这四项，不覆盖其他写入、其他候选或后续任务，不包含 [FX07 授权](#fx07)。

<a id="dispatch-r4"></a>
## 历史派发 FINAL-R4 · 2026-12-21 · 已复审，不再执行

> [FINAL-R3 独立复审：FX06-FINAL BLOCK](#r3-review)。**8 张功能断言均通过，只修诊断与交接。** 先读根 [CLAUDE.md](../../CLAUDE.md)。整轮只做以下 16 步：1 张交接卡、5 张诊断卡、复用 FA01–10。按此顺序串行，不跟随历史卡的“下一张”。只获派单卡则完成该卡即停。

- **01 · 开工**：[FA10-C](#fa10-c) 核 R3 基线、划分目录，从第一条命令开始单独记 rc。本步不冻结。
- **02–03 · 错误字段和计数**：先读[共用规则](#r4-repair)，做 [J03-FA4](execution/08-acceptance.md#j03-fa4) → [G11-FA4](execution/07-algorithms.md#g11-fa4)。G11 同时修尾槽存储的字节显示，只改一次。
- **04–06 · 其余字节显示**：[C05-FA4](execution/06-connected.md#c05-fa4) → [I07-FA4](execution/05-iocp.md#i07-fa4)（仅 Windows）→ [G04-FA4](execution/07-algorithms.md#g04-fa4)。J02、G05、J04 不改。
- **07–16 · 统一验收**：五卡核齐后按[原合同](#acceptance)做 [FA01](#fa01) → Windows [FA02](#fa02)–[FA04](#fa04) → Linux [FA05](#fa05)–[FA07](#fa07) → Android [FA08](#fa08)–[FA09](#fa09) → [FA10](#fa10)。前一平台收尾且记录完最后一个 rc 才开始下一平台，含传包。交接即停，等待 [FX06-FINAL-R4](#fx06-final-r4)。Flash 不自签、不执行 FX07。

**硬停止规则（覆盖历史续跑说明）**：只冻结一次。配置失败不构建，构建失败不列举、不跑测。首次非预期失败、实值不符、漏跑、改动超出范围、命令或 rc 缺失且无同次原件、平台或权限不足，立即停止整轮。仅按 FA10 报已完成项、首错、原件和未运行项；不得自行修补、补跑、重冻、提前启动下一平台。已核实的预期源码差异和夹具内预期失败不算意外；正式外层 CTest 必须 rc=0。Android 只交叉编译链接，不运行、不操作设备，运行记 NOT-RUN。

<a id="r4-repair"></a>
### FINAL-R4 · 5 张诊断卡共用规则

1. **仅冻结前**直接改原仓库 `tests/udp_loopback.cpp::run_j03`、`tests/algorithms.cpp::run_g11/run_g04`、`tests/connected.cpp::run_c05`、`tests/iocp_ops.cpp::run_i07`。只动诊断变量、格式参数、字节显示及 G11 尾槽检查计数。保留原输入、收发次序、次数、断言、失败码和对象寿命。不改其他函数、共享头、生产、Asio、构建、工具或文档。不写临时脚本，不用 FE 工具。
2. **P2-03 · 二进制显示**（G11、C05、I07、G04）：在各自函数内用小 lambda，已有 `byte_text` 可复用。输入是指针和明确长度；按 `unsigned char` 逐字节显示，可打印字符照常显示，其他字节转为 `0x` 加两位十六进制。禁止用 `strlen`、裸 `%s`、`%.4s` 或未转义的 `.c_str()` 输出原始数据。先生成不含 NUL 的显示串，再用 `%s` 输出它。实际报文最多取 `min(实测长度, 缓冲容量)`，长度字段仍报原值；**快照**按存储容量比较和显示，不把哨兵当长度。成功和失败引用同一份显示结果；仍用原始字节做断言。
3. **逐卡核对**：每卡先记“已改，待实测”。对照格式串逐个检查参数的类型、实值来源和次序，检查 `fail` 能显示组、字段、期望、实值和适用下标。按卡尾推演错误样本，另记为静态推演，不在候选注入故障、改用例数据或另造驱动。不得为打印再调用收发、条件或 `available()`。
4. **冻结前核对**：五卡齐后按 [FA10-C](#fa10-c) 再比对五项输入。只有 `tests/` 预期 `git diff --no-index` rc=1，逐块确认只触及上述四文件五函数，其余四项均 rc=0。缺项在冻结前限本卡补齐，不接管非空 `build/native`。只按 FA01 生成一个新包。
5. **验证方式**：FA02、03、05、06 按[原生命令](#native)跑完整 `ctest --preset debug` 或 `release`，保留 `-V`、`--output-log`、`--output-junit` 和真实 rc。Windows 每配置 106 项关注 5 项，Linux 每配置 105 项关注 4 项（无 I07），共 **18 个用例运行位置**。每次全量后先查本配置各场景实值再继续；FA10 列用例、配置、日志行和实值。只获派单张诊断卡时在干净开发树按[统一命令](flash-build.md#commands)配置、构建，成功后用 `ctest --preset debug -R "^mmsg[.]J03$" -V --output-log "<E>/J03.log"`（替换两处 ID）核恰 1 项，不替代整轮。无可用树先停报。

<a id="r3-review"></a>
### FINAL-R3 独立只读复审 · 2026-12-21 · FX06-FINAL BLOCK

**执行到 FA10，19 步有执行记录，不等于 19 步验收通过。** `E:/tmp/fr3-frozen/candidate.tar` SHA-256 `f81c8032a5fd937c631bc04a0daa9d0997109ada5ee91687ef2b00e3cfdb69df`，与 `yukin-kunpeng:/root/fr3-candidate.tar` 及远端对照包一致。相对 E 只改四个测试文件八个函数；生产、Asio、根构建未变。三端受测内容一致；Linux `tar --compare` rc=1，736 项均仅访问模式不同。未发现新的生产缺陷。

- **运行 PASS**：W=`E:/tmp/fr3-win-ev/`，L=`yukin-kunpeng:/root/fr3-final/E/`。两端 Debug、Release 分别各 106/106、105/105，主 CTest rc=0，JUnit 共 422 项无失败、跳过或禁用。两端 Debug Q06、Q08 各 20 次，合计 80/80；消费者矩阵、四负例、Linux 两份 ELF 导入通过。`-FA4` 卡尾 W/L 数字是 R3 对应 `debug-full.log` 的行号，源码行也是 R3 坐标。
- **Android 编译链接 PASS / run NOT-RUN**：`E:/tmp/fr3-android-ev/`，NDK r28c、arm64-v8a API 24；两份 ELF、四对象、符号和六份摘要复核一致。R2 设备结果不转签。
- **功能断言 8/8 PASS**：C05 四组发送写回和 J02 逐槽三字段均已补齐。J03、G11、C05、I07、G04 仅退诊断；J02、G05、J04 保留通过。P2-01 的 `source_changed=0` 在四份原始日志可见；两处 flags 实参与期望对调、P2-02 首错后虚计、P2-03 内嵌 NUL 截断由源码静态核实，未做变异。
- **[17 类反例](#checks) 17/17 PASS**：原序 ① W397、455；② W454、500–502；③ W100–102、135；④ W138–139、455；⑤ W739、752–783、788、801–832；⑥ W594–601；⑦ W256；⑧ W365、617–619、L1048；⑨ W364–365 及 `win_iocp_mmsg_service.hpp:70–73`；⑩ W399；⑪ W699–704；⑫ W857、879–888、L860–868（Q01 结合 `tests/composed_loopback.cpp:272,349–350` 非零出口）；⑬ W636–637；⑭ W478–484、500–502；⑮ W935、942；⑯ W968；⑰ W1191–1192、1293、L1191–1192、1316。判定器自检另列：错序 W936–937、949，深度 W969–971，X04 W1188、1290 各 80/80。
- **FA10-B / FA10 局部 BLOCK**：平台串行、Linux 原包保留和 FA09 分条记录已有改进。多命令共用 rc、内联循环和重打包见 [FA10-C](#fa10-c)。保留 R3 全部原件，不补造历史命令或将运行 PASS 转为整轮 PASS。

<a id="dispatch-r3"></a>
## 历史派发 FINAL-R3 · 已复审，不再执行

> [FINAL-R2 独立复审：FX06-FINAL BLOCK](#r2-review)。先读根 [CLAUDE.md](../../CLAUDE.md)。**只执行本清单**，不要从旧卡的“下一张”跳转。共 19 步：1 张交接与失败处理卡、2 张断言兼诊断卡、6 张仅诊断卡、复用 10 张验收卡。独立复审及 FX07 不在 Flash 授权内。只派单卡时做完即停。

- **01 · 开工**：[FA10-B](#fa10-b) 核候选 E 和旧记录，确定本轮目录与逐条记录方法。此时不冻结。第 02–09 步先读[共用规则](#r3-repair)，只做带 `-FA3` 的子卡。
- **02–03 · 两处断言**：[C05-FA3](execution/06-connected.md#c05-fa3) 发送端写回 → [J02-FA3](execution/08-acceptance.md#j02-fa3) 尾槽区分性。两卡同时完成本函数实值输出。
- **04–05 · 截断诊断**：[J03-FA3](execution/08-acceptance.md#j03-fa3) → [I07-FA3](execution/05-iocp.md#i07-fa3)（仅 Windows）。
- **06–09 · 组合与错误诊断**：[G04-FA3](execution/07-algorithms.md#g04-fa3) → [G05-FA3](execution/07-algorithms.md#g05-fa3) → [G11-FA3](execution/07-algorithms.md#g11-fa3) → [J04-FA3](execution/08-acceptance.md#j04-fa3)。
- **10–19 · 验收**：执行[冻结前核对](#r3-repair)，再按[原验收命令](#acceptance)做 [FA01](#fa01) → Windows FA02–04 → Linux FA05–07 → Android FA08–09 → [FA10](#fa10)。上一平台最后一条命令结束并记下结果，才开始下一平台（包括传包）。交接即停，等待 [FX06-FINAL-R3](#fx06-final-r3)。

**本轮硬停止规则，优先于下文历史说明**：只冻结一次。首次非预期失败、实值不符、漏跑、输入有变、命令结果丢失且无同次原件、缺少权限或平台不可用时，停止本轮，按 FA10 交接已完成项、首错、原件和未运行项。配置失败不构建，构建失败不执行 `ctest -N` 或正式测试；不并行预启动后续命令，不自行修补、重试或冻结下一候选。等用户明确授权再继续。按卡核实的预期差异、负例夹具内部的预期失败及 Android 无设备不属意外失败；外层 CTest 必须 rc=0。

<a id="r3-repair"></a>
### FINAL-R3 · 8 张测试卡共用规则

1. **改动范围**：仅在冻结前修改原树 `tests/connected.cpp`、`tests/udp_loopback.cpp`、`tests/iocp_ops.cpp`、`tests/algorithms.cpp` 中续卡点名的 8 个函数。可用函数内局部变量、lambda 和必要的标准头；不抽共享框架，不动其他用例、`main`、`support.hpp`、生产、Asio、构建、工具或文档。保留原用例名、超时、真实 I/O、调用次数、对象寿命、现有正反对照和非零失败出口。禁止临时脚本、FE 工具和日志重判。
2. **怎样记录**：每个场景在变量仍有效时打印 `用例/场景、expected、actual`。期望可以写常量；实值从返回值、回调记录、描述符、条件轨迹、实际缓冲和循环计数取。首错下标从检查结果取，无错记 `-1`；检查数在逐项比较时累加，不能用数组大小冒充。错误码保留类别和值（可用 `mmsg_test::ec_text`），内容按实际长度且不超过缓冲容量输出，含零字节时给出可辨的字节值。不要为打印再次调用收发、`available()` 或条件；复用 ec、缓冲前保存首次结果。禁止用固定 `PASS` 串、期望值或单个 `ok=1` 代替观测。
3. **失败出口**：原判据不放宽，失败给出组、字段、期望、实值及适用下标，返回非零；例如回调次数错误要报次数，payload 错要报实际内容。未执行的检查不得填预期成功值。只改诊断的卡不改收发次序、数据、判断方式或生产接口。不要注入变异。
4. **冻结前核对**：每卡先记“已改，待实测”。8 卡齐后，对照 [E](#r2-review) 检查差异仅在授权范围；逐场景核实格式参数类型、字符串换行转义、整数窄化、生命周期、失败返回值及成功输出来源。发现遗漏在冻结前限本卡补齐。未齐不得打包。不要接管已有 `build/native`，不为每卡另冻结或运行临时驱动。
5. **如何验收**：FA02、03、05、06 分别按[原生命令](#native)全量运行 `-V`、留原始日志和 JUnit。Windows 每配置 106 项中核 8 项，Linux 每配置 105 项中核 7 项（无 I07），共 30 个用例运行位置；FA10 按用例、配置列出实值和原始日志行，不能只报汇总。单独获派某卡时，限可用的干净开发树按[统一命令](flash-build.md#commands)配置构建，成功后用 `ctest --preset debug -R "^mmsg[.]C05$" -V --output-log "<E>/C05.log"`（替换两处 ID）核恰 1 项，不替代整轮。

<a id="r2-review"></a>
### FINAL-R2 独立只读复审 · 2026-12-21 · FX06-FINAL BLOCK

**候选 E**：`E:/tmp/fr2e-frozen/candidate.tar`，SHA-256 `7ae283ec2721245b502b2b9e78abfa7921d168b794fac1c3ec4cee40425f1868`。与首轮相比只改上述四个测试文件，三端受测输入一致，Asio 固定且干净。未发现新的生产缺陷。功能断言 6 张 PASS、C05-FA BLOCK、J02-FA 局部退修；P2-02 诊断与 P2-03 交接另判，不能把常量摘要当成实测。

- **实测原件**：W 位于 `E:/tmp/fr2e-win-ev/`，L 位于 `yukin-kunpeng:/root/fr2e-final/E/`；下文及 `-FA3` 卡的 W/L 数字是候选 E 的 `debug-full.log` 行号，源码行也以 E 为准。Windows x64 IOCP 两配置各 106/106，Linux AArch64 epoll 两配置各 105/105，四轮主 CTest rc=0，合计 422/422，四份 JUnit 均无失败、跳过或禁用；两端 Debug Q06、Q08 各 20 次，共 80/80。消费者双配置、负例及 Linux 两个 ELF 通过，E 平台顺序符合合同，未见混用 A–D 结果或新增临时驱动。
- **Android**：`E:/tmp/fr2e-android-ev/` 两份消费者链接、四对象实例化、符号和六份摘要通过。`E:/tmp/fr2e-android-dev-ev/` 两个 Android 16 真机消费者与宿主摘要一致，均 `consumer ok`。另七项 J02/J03/J04、C05、G04/G05/G11 无测试程序，启动 rc=127，**NOT-RUN**。真机结果仅属 E 的补充，不等于 Android 全量；本轮不派发设备操作。
- **[17 类反例](#checks) 17/17 PASS**：按原序，① W390、445；② W444；③ W100–102、135；④ W138–139、445；⑤ W724、737–768、773、786–817；⑥ W584–591；⑦ W256；⑧ W358、607–609、L1033；⑨ W357–358 及 `win_iocp_mmsg_service.hpp:70–73`；⑩ W391–392；⑪ W685–690；⑫ W842–845、864–873、L844–853（Q01 只输出进程，结合 `tests/composed_loopback.cpp:250–385` 的非零出口）；⑬ W626–627；⑭ W468–474、490–492；⑮ W920、927；⑯ W953；⑰ W1175–1176、1277、L1176–1177、1301。
- **自检与静态推演**：错序自检 W921–922、934，深度自检 W954–956，两个 X04 自检 W1172、1274，各 80/80。C05 漏写发送长度、J02 跨槽复制仍可能通过是静态推演，未实际变异。失败候选和命令缺件见 [FA10-B](#fa10-b)。以上旧结果不转签。

<a id="dispatch-r2"></a>
## 历史派发 FINAL-R2 · 已复审，不再执行

> 先读 [CLAUDE.md](../../CLAUDE.md) 和本节。**整轮共 19 步：1 张交接追补 + 5 组 8 张测试追补 + 复用 10 张验收卡**。只按以下顺序串行，不按分册的旧编号顺序。只派单卡时做完即停。旧卡的改生产、改构建权限不恢复。独立复审、FX07 不属于 Flash 工作。

- **01 · 交接**：[FA10-A](#fa10-a) 仅核首轮交接、划清新旧目录，确定记录方式。首轮缺件不可补造，不能为补旧记录重跑。
- **02–03 · P1-01 截断**：[J03-FA](execution/08-acceptance.md#j03-fa) → [I07-FA](execution/05-iocp.md#i07-fa)（仅 Windows）。分别验公共入口和 IOCP service。
- **04 · P1-02 零长包与空批次**：[C05-FA](execution/06-connected.md#c05-fa)。
- **05 · P1-03 首轮零条件**：[G04-FA](execution/07-algorithms.md#g04-fa)。
- **06–07 · P1-04 12 槽限 1**：[G05-FA](execution/07-algorithms.md#g05-fa) → [G11-FA](execution/07-algorithms.md#g11-fa)。
- **08–09 · P2-01 元数据**：[J02-FA](execution/08-acceptance.md#j02-fa) → [J04-FA](execution/08-acceptance.md#j04-fa)。
- **10–19 · 全部追补完成后才冻结**：按[原验收步骤](#acceptance)对新候选执行 FA01 → Windows FA02–04 → Linux FA05–07 → Android FA08–09 → FA10。**上一平台最后一条命令结束并记下结果，才启动下一平台**，包括传包、配置和后台任务。不交叉执行。平台不可用或失败按原合同收尾。FA10 后停在 [FX06-FINAL-R2](#fx06-final-r2) 前。

<a id="repair"></a>
### 8 张测试追补共用边界与验证

- 前一项完成后再做下一项。**仅在冻结前**直接修改原仓库 `tests/udp_loopback.cpp`、`tests/iocp_ops.cpp`、`tests/connected.cpp`、`tests/algorithms.cpp` 中卡尾指定函数及必要的本文件小辅助、include。保留旧对照、用例名、注册、超时和 `main` 非零退出。不要改 `include/`、Asio、`support.hpp`、CMake、工具或文档，不在首轮副本上改。若原树受测输入与[首轮候选](#first-review)已有其他差异，先报告，不能覆盖。
- 每卡先核对原入口、触发条件和失败出口，写完对照卡尾逐项检查。真实回环、动态端口；每次投包查 ec 和实际长度，检查非消费就绪时只对**非空**报文用 `available`，不以 `available()==0` 推断没有零长包。原生反查用非阻塞接收，核内容、长度、适用的来源，空队列只接受 `asio::error::would_block`。先核错误再读结果，不睡眠、不无限等候；沿用 CTest 超时。
- 默认异步发起后回调 0，驱动并排空后恰 1，检查完整 `error_code` 和条数；再次使用已停止的 context 先 `restart()`。借用对象与记录须活过操作，含失败退出；不能在有在途操作时提前释放缓冲。每个新增场景打印用例、分支、关键期望与**实际值**，逐槽检查用计数和首错下标汇总；错误打印具体字段并使 `main` 非零，Release 同样有效。禁止只打印、仅用 `assert` 或另写脚本验收。
- **整轮只冻结一次**：逐卡记录“已改，待实测”，不接管原仓库非空的 `build/native`。在 FA02、03、05、06 各自的 `ctest --preset … -V --output-log … --output-junit …` 全量中，按卡尾列明的 `mmsg.<ID>` 逐一核实实值并在 FA10 回填结论。Windows 每配置关注 **8** 项，Linux **7** 项（无 I07），全量仍是 **106 / 105**，不得只跑子集。FA09 的四对象也必须用新包。若单独获派测试卡，在本卡可用的干净开发树按[统一命令](flash-build.md#commands)配置、构建，再用 `ctest --preset debug -R "^mmsg[.]J03$" -V --output-log "<E>/J03.log"`（替换两处 ID），应恰 1 项；无可用树先报缺口。单卡结果不能代替最终全量。
- 若发现真实生产错误、需扩大路径或改合同，停下报对应卡、首个失败与原件，不放宽断言。冻结后测试也不可再改；输入有变化须另起候选，不拼接结果。

<a id="first-review"></a>
### 首轮独立只读复审记录 · 2026-12-21

**FA01–09 PASS，FA10 局部 BLOCK；FX06-FINAL BLOCK，FX07 未放行。** 17/17 类核心反例通过，未发现新的生产缺陷。另有上列 5 组原功能测试缺口：首轮确实运行了这些进程，但缺少必要的输入或断言。下列 PASS 只属于首轮，不勾历史卡、不转签新候选。

- FA01：`E:/tmp/fa-frozen/candidate.tar` 与 `yukin-kunpeng:/root/fa-candidate.tar` 同为 `a32ae64e0042799194a1b7bc9366a8a9eaa482f8e4341eacfd94c2ffe2700463`。Asio 提交及版本头符合 [FA01](#fa01)，依赖干净。原树和 Windows、Android 构建输入对比一致；Linux `tar --compare` rc=1，只报权限差异，未报内容差异。
- FA02–04：`E:/tmp/fa-win-src`、`E:/tmp/fa-win-ev/`（W）。MSVC 19.44、SDK 10.0.26100.0、x64 IOCP、`_WIN32_WINNT=0x0601`。Debug、Release 各 106/106，`*-full.log:1271`、`*-ctest.out:1279` rc=0。
- FA05–07：`yukin-kunpeng:/root/fa-final/S`、同级 `E/`（L）。AArch64 epoll、GCC 12.3.1、glibc 2.38。Debug、Release 各 105/105，`*-full.log:1296`，`*-ctest.out` rc=0。`fa07-readelf.txt` 两个 ELF64/AArch64 均导入 `sendmmsg/recvmmsg@GLIBC_2.17`。
- W/L：四份 `*-full.xml` 共 422 项，失败、禁用、跳过均 0。`debug-stress.log` 各 Q06/Q08 各 20 次，合计 80 次，分别收齐 1500/2048。`*-consumers.log` 每配置两组 ON 各 3/3，两组 OFF 均 0 项且构建成功。四个负例各配置均按预期阶段失败，B02、G14 命中指定编译诊断，X04 真实对照见下。
- FA08–09：`E:/tmp/fa-android-src`、`E:/tmp/fa-android-ev/`。NDK r28c、Clang 19.0.1、arm64-v8a API 24。`fa08-readelf.txt:78–79,200–201` 两份 ELF 均有两种 `@LIBC` 导入；`fa09-nm-*.txt` 有两份 `run_g13`、`run_d10`、`run_c07`，版本化符号不同，六份产物摘要复算一致。编译链接 PASS，运行 NOT-RUN。

**按[17 类](#checks)原序的首轮 PASS 定位**（W/L 后数字为本端 `debug-full.log` 行号，均为历史坐标）：

1. C07、J09：W439、384–385，5 字节和 4 字节均计 1 条。
2. C07、FM03：W438、484–486，收发各检查 32 项，三批 `data_ok=1`。
3. D08/D10：W100–102、135，96 段、第 65 段地址正确、长度 2。
4. D10/C07：W138–139、439，2+3 段回环 `ABCDE`。
5. G13 双程序：W715、728–759、764、777–808，每程序 16 次预投、16 次完成，带条件 12 组各 1 条、对照 4 组各 2 条。此项不代替 12 槽测试。
6. T10：W578–585，8 组发起栈 0、完成一次，执行位置正确。
7. A02：W256，work 销毁前、中、后 `stopped=0/0/1`。
8. T11/J07/R08：W601–603、352–353、L1024，释放、0 回调、哨兵保留。
9. J07：W352–353，已收 4 字节未派发；`win_iocp_mmsg_service.hpp:70–73` 提交私有来源地址。
10. J09：W386–387，旧 3、新 5、两来源不同，再读 `would_block`。
11. G08：W677–682，0/1 各问一次，进度 `[0,1]`。
12. Q01/Q02：W833–836、855–864，L835–844。Q01 成功值未打印，核 `composed_loopback.cpp:250–385`；Q02 在途后结果 2/1/1。
13. G02：W620–621，1024+476，部分消费 3 后偏移 3。
14. FM01/FM03：W462–469、484–486，L464–466，校准有效，`zero_extra=1/0/1`。
15. Q06：W911、917–918，1500 项逐包核对、94 轮、无错序。
16. Q08：W943–944，正式内联 2048 次，深度最大 1、退出 0。
17. X04：W1165–1166、1267，L1167–1168、1292。0/2 份分别命中 Asio 未定义/重复定义，1 份 `missing_src/build/with_src_ctest.log:18` 输出 `consumer ok`。

**分开记录**：以上实测由执行者运行，复核者只读原件和源码。判定器自检包括 W912–913、925 错序定位 7/3/10，W945–947 拒绝零执行、深度 9，X04 两进程各 80/80。卡尾所述可能漏检是静态推演，未在候选上注入变异。交接和顺序偏差见 [FA10-A](#fa10-a)。

<a id="acceptance"></a>
## 最终验收原合同 · 测试追补后复用

以下只约束[派发单](#dispatch-r4)第 07–16 步。FINAL-R4 完成 G04-FA4 后才进入 FA01，开工对照为 [R3 候选](#r3-review)。命令和产品判据沿用原合同，记录按 [FA10-C](#fa10-c)，失败处理按[本轮硬停止规则](#dispatch-r4)。旧卡的另起候选、继续其他平台或补跑说明均不构成自动授权。

> 给 Flash：先读根 [CLAUDE.md](../../CLAUDE.md)。获派整轮时按本页执行 **FA01–FA10**，逐卡核对、逐卡交接。只验证同一份最终候选，不改源码、测试、构建、工具和文档。交到 **FX06-FINAL** 前停止，不自签、不启动子代理、不执行 FX07。只派单卡时不得自动继续。

1. **A · 唯一候选**：[FA01](#fa01)。未完成不得运行平台卡。
2. **B · Windows x64 / IOCP（FX03）**：[FA02 Debug](#fa02) → [FA03 Release](#fa03) → [FA04 压力与消费者](#fa04)。
3. **C · Linux AArch64 / epoll（FX04）**：[FA05 Debug](#fa05) → [FA06 Release](#fa06) → [FA07 压力、消费者与 ELF](#fa07)。
4. **D · Android arm64-v8a（FX05）**：[FA08 消费者](#fa08) → [FA09 四份对象](#fa09)。
5. **E · 交接**：[FA10](#fa10) 汇齐三端原始结果，Flash 到此停止。另由独立复核者执行 [FX06-FINAL](#fx06-final)。通过后仍需用户明确授权才可执行 [FX07](#fx07)。

B、C、D 只依赖 A，按上列顺序串行做。某平台不可用时标 `NOT-RUN`，说明缺什么，整轮获派时可继续其他独立平台；失败时停止该分支并保留现场。候选不一致、需改代码、需额外权限或统一入口不足，停止并报告。FA10 可交接不完整结果，但不得报齐或申请通过。

> **FINAL-R3、FINAL-R4 覆盖上段的续跑条款**：任一平台不可用或发生非预期失败，整轮停止。仅交接已有原件、失败和未运行项，不启动下一平台、补跑或重新打包。

<a id="contract"></a>
## 本次判定依据

- **产品范围不变**：[主计划 §5](udp-mmsg-extension-plan.md) 的 M1–M3 功能、[M4 X01–X09](execution/08-acceptance.md) 的多 TU 与跨平台交付、[原 FX06](flash-fix/07-delivery.md#fx06) 的独立复核全部保留。配置、用例及命令以本页和[统一入口](flash-build.md#commands)为准。
- **本次只验产品**：[FX06-R7 BLOCK](flash-fix/14-fx06-r7.md#r7-results) 原样归档。FE01–05 的解析器缺陷、R6 的三份历史回传缺件都不再是新候选的前置。保留旧工具和证据；不运行或修改它们，不做新索引，不补写历史日志，不将 R6、R7 或 CM 的结果转签本轮。新候选自己的原件仍须可读可核。
- **谁做判定**：C++ 用例的有效断言和非零失败出口验证行为，CMake 夹具验证预期编译、链接失败的阶段与原因，CTest 调度并报告。禁止自制构建、验收、日志判分、复制或清理脚本（含内联和远端），不得重试到绿。测试全绿但断言无法拒绝反例，独立复核仍为 `BLOCK`。
- **交付边界**：只判断固定 Asio 版本、列明平台的语义和生命周期，不宣称 Android 运行通过或性能收益。计划批准、Flash 执行完成、独立验收通过、获准记录是四件事。

<a id="evidence"></a>
## 每张卡只留这些证据

1. 每端使用本轮全新短路径，解包后的源码根叫 `<S>`；另建不在源码树内的空目录 `<E>` 存本端证据。下文 `<…>` 均替换成实际绝对路径；`<E>` 不能三端共用。用文件工具或 `cmake -E make_directory` 建目录。允许保留唯一候选包、本轮隔离源码树、构建产物和原始证据，不覆盖旧目录。
2. 一条命令一个真实退出码。记录候选 SHA-256、平台、工具链、配置、cwd、实际命令、rc、原始输出路径。配置、首构建、名单、消费者、符号检查分别保存 stdout/stderr，例如在命令末尾直接加 `> "<E>/debug-build.log" 2>&1`；CTest 以 `-V --output-log` 保存实值，全量另存 JUnit。命令及 rc 可直接写在交接回复或一份简短纯文本记录里。不要经管道丢失退出码。
3. `-N` 只核名单。实际全量对照完整测试名、配置和进程数，漏项、重复、失败、跳过、超时、未运行分列。日志中 `selfcheck` 的受控错误不是正式运行失败。只摘录关键实值和对应路径，不把每行日志再抄一遍。新跑失败保留首错，不能用历史成功输出顶替。
4. 每卡核对自己使用的目录，交代新增、保留、清理、未测及原因。受测文件发生任何变化，停止、另起候选，不能拼接不同版本的结果。只缺本轮某份证据时先找同次原件，不补造；确需重跑须说明范围，另用新目录并保留原失败。

<a id="fa01"></a>
## A · [ ] FA01 冻结一次，三端使用同一输入

**前置 / 边界**：从本仓库根开始，只读原树。现场无根提交且 `build/native/debug`、`release` 已非空，不能只靠 `HEAD`、`git archive` 或旧的 53 文件清单。先检查工作树、未跟踪输入、被忽略目录，以及拟用的新目录。不得清空缓存、重置、提交或改依赖。

```sh
git status --short --branch -uall
git -C third_party/asio rev-parse HEAD
git -C third_party/asio status --short --untracked-files=all
cmake -E sha256sum third_party/asio/include/asio/version.hpp
cmake --version
ctest --version
```

**冻结**：固定 standalone Asio 1.38.2，提交 `8806a6803cde7054c3049d3666d3ec36786568c5`，版本头 SHA-256 `cc70cb60688b0b7160176d73b8a85869e86da78864918f44763db99806c10fe5`。确认依赖干净，检查下列目录内没有无关文件、外部链接或产物。`<F>` 为新建的冻结目录。用原生 CMake 生成一次验收输入包，**不是日常备份**：

```sh
cmake -E tar cf "<F>/candidate.tar" CMakeLists.txt CMakePresets.json include tests third_party/asio/include
cmake -E tar tf "<F>/candidate.tar"
cmake -E sha256sum "<F>/candidate.tar"
```

**验证与预期**：核完整归档名单，含 `tests/cmake/`、`tests/compile_fail/`、`tests/consumer/`、所有未跟踪受测输入及固定依赖头，不能含 `build/`、历史工具和旧结果。归档 SHA-256 是本轮候选 ID，名单和摘要留在 `<F>`，至此 FA01 完成。

**各平台开工时**：只传同一个包，先用 `cmake -E sha256sum "<包的本端路径>"` 对照候选 ID，再在该端全新空 `<S>` 中执行 `cmake -E tar xf "<包的本端路径>"`。不让各端自行打包、转行尾或复用旧树。后续从该端 `<S>` 根运行，构建和日志只写 `<S>/build/` 和 `<E>`。结束按 [FA10](#fa10) 核输入。

**[首轮 FA01 PASS](#first-review)；FINAL-R2 新冻结前检查**：按 [FA10](#fa10) 的输入比对方式，以首轮 Windows 副本为对照，只允许[指定四个测试文件](#repair)发生预期变化。`git diff --no-index` 发现差异时 rc=1，须核具体文件和改动内容，不能把任意非零当成符合预期。新包使用全新 `<F>` 和实际计算的新摘要，不能仅凭 tar 摘要不同断定改动范围正确。

**FINAL-R3 · 本卡新增前置**：以 `E:/tmp/fr2e-win-src/` 为基线完成[冻结前核对](#r3-repair)。与 E 的预期差异只在四个测试文件，审阅具体差异；此后受测输入只读。冻结、列包和算摘要分三条命令记录。保留本轮本地原包及 Linux 传输包到独立复审结束；三端各自先验包后解包。不能把 `<E>`（证据目录占位符）误作旧候选 E。

**FINAL-R4 · 用本条替代旧基线**：以 `E:/tmp/fr3-win-src/` 为对照完成[冻结前核对](#r4-repair)。本卡每个命令块按行分别执行和记录，`tar cf` 全轮仅此一次。每端解包前先完成摘要命令、核相同并记 rc，不能把验包和解包打在同一次远端调用中。两地原包保留至复审结束。

<a id="native"></a>
## B/C · 原生平台共用步骤

在各自 `<S>` 根执行。CMake 和 CTest ≥ 3.21。按卡选对应配置命令，配置成功后只运行对应一组，不重跑另一组。下列文件名相对本端 `<E>`，配置与首构建也按[证据约定](#evidence)留日志。

```sh
cmake --build --preset debug --verbose
ctest --preset debug -N
ctest --preset debug -V --output-log "<E>/debug-full.log" --output-junit "<E>/debug-full.xml"
```

```sh
cmake --build --preset release --verbose
ctest --preset release -N
ctest --preset release -V --output-log "<E>/release-full.log" --output-junit "<E>/release-full.xml"
```

**两配置都要核**：以下三项是每次全量的检查点，不另造测试。

- `tests/CMakeLists.txt` 注册的本端全部用例均实际执行。Windows 当前 106，Linux 当前 105，Debug 和 Release 各一轮；不得给全量添加过滤器。核 J01–09、C01–09、T01–11、G01–14、`G13.versioned`、Q01–08 及平台组；按完整名单核其他项，不能只看总数。旧 Release 子集、空选集不能代替全量。
- **四项负例**：留存对应 `build/native/<配置小写>/tests/` 内 B02 子工程、`compile_fail_jobs/` 下各阶段日志和缓存。B02 禁用后端须命中本平台指定诊断；G14 须命中 `src.hpp must not be included when ASIO_HEADER_ONLY is defined`。两个 X04 进程各自自检 80/80；真实 0 份实现 TU 报 Asio 相关未定义符号，1 份链接并由子 CTest 输出 `consumer ok`，2 份报重复定义。必须核实际目标、配置和失败阶段，配置失败或任意非零都不能充数。
- **行为实值**：对照下方[17 类反例](#checks)在本轮 `-V` 中定位关键结果，区分实测与夹具自检。不打印成功值的用例标明实际进程与对应 C++ 断言位置，不编造实值。缺少有效断言转独立复核，不加 Python 判据。

<a id="stress"></a>
### FA04 / FA07 共用：Debug 压力与双配置消费者

```sh
ctest --preset stress -N
ctest --preset stress --repeat until-fail:20 -V --output-log "<E>/debug-stress.log"
cmake --build --preset debug --target mmsg_check_consumers
cmake --build --preset release --target mmsg_check_consumers
```

- **压力**：只选 Q06、Q08。各 20 次实际执行，按每次启动和完成核对，不能由 `2/2` 推断 40 次。每轮 Q06 收齐 1500、Q08 收齐 2048，均 `complete=1 timed_out=0 errors=0 stopped=0 exception=0 ready=1 joined=1 exited=1 missing=0`。Q06 发送步长 1–16、终点 1500，核顺序；Q08 核正式操作的内联深度。任一次失败即保留该次及此前记录，余次未运行不算通过。
- **消费者**：每配置记录目标输出的 `CM05 matrix base_dir` 和实际 artifact。自检 16/16；默认与显式同版 Asio 各有 ON、OFF。两组 ON 各 3/3（两种独立构建模式），两组 OFF 各 0 项但均构建成功。父项目 C++17 与 `BUILD_TESTING` 保持，消费目标 C++20+、`ASIO_STANDALONE`；header-only 不含实现 TU，separate 各编译组宏一致且恰有一份 `src.cpp`。核末尾 `FX02 PASS` 对应本配置。OFF 不是运行通过。

<a id="fa02"></a>
### [ ] FA02 · Windows x64 Debug 全量

- **前置 / 命令**：FA01，Windows 独立 `<S>`，VS 2022 x64。执行 `cmake --preset debug -G "Visual Studio 17 2022" -A x64`，再执行[Debug 步骤](#native)。
- **验证与预期**：记录 MSVC、SDK、架构、实际 `_WIN32_WINNT`（编译参数或 Asio 首构建的 `Assuming ...` 消息，不猜值）。核 `include/mmsg/detail/config.hpp` 的 IOCP 编译约束、W01–04、I01–09、B02 `requires IOCP`，无 Linux P/R。106/106、rc=0；I06 代理完成一次且 `frees_at_call=1`，J07/09 核派发前内核完成与销毁、重开，J08 `first=(ok,1)`、尾槽 31 项。

<a id="fa03"></a>
### [ ] FA03 · Windows x64 Release 全量

- **前置 / 命令**：FA02，同一 `<S>`、未使用的 Release 树。执行 `cmake --preset release -G "Visual Studio 17 2022" -A x64`，再执行[Release 步骤](#native)。
- **验证与预期**：106/106、rc=0。实际进程在 `Release/`，四个负例传 `-DCONFIG=Release`，子构建选 Release。核 T10、T11、G13 两版本、Q02、Q05 的断言和实值没有随 `NDEBUG` 消失；首构建无 C4477。

<a id="fa04"></a>
### [ ] FA04 · Windows 压力与消费者

- **前置**：FA02、FA03。执行[共用步骤](#stress)，记录两个配置各自的矩阵目录。
- **预期**：压力 20+20 次符合要求；两配置各四组，实际 `consumer_header_only.exe`、`consumer_separate.exe` 位于对应配置目录。保留原始日志和子工程结果，不从目录名猜配置。

<a id="fa05"></a>
### [ ] FA05 · Linux AArch64 Debug 全量

- **前置 / 命令**：FA01，使用已授权的原生 AArch64 主机，如 `yukin-kunpeng`，新目录不能覆盖 `~/mmsg_r6` 等旧轮。记录 `uname -m`、`uname -r`、libc、实际编译器、CMake、CTest、Ninja 版本。执行 `cmake --preset debug -G Ninja`，再执行[Debug 步骤](#native)。
- **验证与预期**：`aarch64`，根及负例子缓存 Debug。核 `config.hpp` 要求 epoll 且未选默认 io_uring；P01–04、R01–08、B02 `requires the epoll reactor`，无 W/I。105/105、rc=0。R05 五组核发起栈 0 及执行器位置，R08 核取消和 abandon；不拿 J09 公共分支证明 Windows Slot-0。Linux x64 不代签。

<a id="fa06"></a>
### [ ] FA06 · Linux AArch64 Release 全量

- **前置 / 命令**：FA05，同一 `<S>`、未使用的 Release 树。执行 `cmake --preset release -G Ninja`，再执行[Release 步骤](#native)。
- **验证与预期**：105/105、rc=0。根缓存及四个负例子缓存均 `CMAKE_BUILD_TYPE=Release`，编译器一致，实际从 Release 构建树运行。核 R05、R08、T11、两版 G13、Q02、Q05 的有效断言和实值。

<a id="fa07"></a>
### [ ] FA07 · Linux 压力、消费者与 ELF

- **前置**：FA05、FA06。执行[共用步骤](#stress)。用 Debug `default-on` 实际输出的两个不同路径执行 `readelf -h --dyn-syms --wide "<consumer_header_only>" "<consumer_separate>"`。
- **验证与预期**：压力 20+20 次，两配置各四组。两个可执行文件均为 ELF64/AArch64，动态符号中均有 `sendmmsg` 和 `recvmmsg` 的 libc 导入。保留二者及原始输出。交接可供复核的远端原件路径；若回传则按字节传输，并比对本轮证据包或原件 SHA-256，不能只交汇总。

<a id="fa08"></a>
## D · [ ] FA08 Android 两种消费者交叉编译与链接

**前置 / 范围**：FA01，另一个干净 `<S>`。按 [CM09](flash-build.md#cm09) 使用官方 NDK r28c（28.2.13676358）、API 24、arm64-v8a。`<LLVM>` 为该 NDK 下 `toolchains/llvm/prebuilt/<宿主>/bin`；PowerShell 调用带引号的可执行路径时在前面加 `&`。只交叉编译，不在宿主执行 Android 测试。

```sh
cmake -S tests/consumer -B build/android -G Ninja "-DCMAKE_TOOLCHAIN_FILE=<NDK>/build/cmake/android.toolchain.cmake" -DANDROID_ABI=arm64-v8a -DANDROID_PLATFORM=android-24 -DCMAKE_BUILD_TYPE=Release -DBUILD_TESTING=OFF
cmake --build build/android --target consumer_header_only consumer_separate --verbose
"<LLVM>/llvm-readelf" -h --dyn-syms --wide build/android/consumer_header_only build/android/consumer_separate
cmake -E sha256sum build/android/consumer_header_only build/android/consumer_separate
```

**验证与预期**：记录 NDK、Clang、target、sysroot、编译宏及两条链接命令。目标 `aarch64-none-linux-android24`，两份 ELF64/AArch64，动态符号均有 `sendmmsg@LIBC`、`recvmmsg@LIBC`；动态导入 `UND` 正常。两种模式都须链接成功。无设备记录 `compile+link PASS / run NOT-RUN`，不因无设备阻塞编译验收。

<a id="fa09"></a>
### [ ] FA09 · Android 四份模板对象

**前置 / 证据**：FA08。原 [FX05 的四对象要求](flash-fix/07-delivery.md#fx05-r3)保留，消费者链接不能证明版本化 G13 等测试实例化。使用根 `tests/CMakeLists.txt` 已有目标，另建 Debug Ninja 树以保留符号。只构建对象，不运行 CTest。

```sh
cmake -S . -B build/android-check -G Ninja "-DCMAKE_TOOLCHAIN_FILE=<NDK>/build/cmake/android.toolchain.cmake" -DANDROID_ABI=arm64-v8a -DANDROID_PLATFORM=android-24 -DCMAKE_BUILD_TYPE=Debug -DBUILD_TESTING=ON
cmake --build build/android-check --verbose --target tests/CMakeFiles/mmsg_algorithms.dir/algorithms.cpp.o tests/CMakeFiles/mmsg_algorithms_versioned.dir/algorithms.cpp.o tests/CMakeFiles/mmsg_batch_layout.dir/batch_layout.cpp.o tests/CMakeFiles/mmsg_connected.dir/connected.cpp.o
```

**验证与预期**：构建前按 `build/android-check/build.ninja` 核实四个对象名；若路径因生成器版本变化，仅替换为对应的实际对象目标，找不到则报告缺口。核四条编译命令使用同一 NDK、ABI、API、C++20 和本候选源码，仅版本化目标有 `ASIO_ENABLE_VERSION_NAMESPACE`。对四个实际对象分别用 `"<LLVM>/llvm-nm" -C "<对象路径>"` 和 `cmake -E sha256sum "<对象路径>"`，核 `run_g13` 两份、`run_d10`、`run_c07` 及版本空间差异。不得用旧对象、手写编译驱动或宿主测试替代。

<a id="fa10"></a>
## E · [ ] FA10 三端结果交接，Flash 到此停止

**前置**：FA01–09 的结果或明确阻塞说明。逐端复核候选包摘要。把原包解到新的只读对照目录，核两份根构建文件、`include/`、`tests/`、`third_party/asio/include/` 与各端 `<S>` 的同名输入，无增删或改写。文件可用 `cmake -E compare_files`，目录可用 `git -c core.autocrlf=false diff --no-index --exit-code --no-ext-diff --no-textconv` 加两个目录路径，或 Linux `diff -qr`。核原仓库受测输入仍对应候选；不要比较生成的 `build/`。仅清理自己新建且确认可删的对照副本，不清候选、构建树或证据。

**交接**：在回复中按下列顺序给出事实，不生成验收程序或机器索引：

1. 候选 ID、原包和各端根路径，Asio 版本与 SHA，工具链，输入复核结果。
2. Windows 和 Linux 各配置：实际名单、执行数和异常项、四负例原因、压力实跑次数和消费者结果；Android 两份 ELF、四对象、运行状态。列关键实值与可复查的本轮原始路径。
3. 实际命令与 rc 所在位置，失败、未测、变更和清理情况。对未解决项给出首个失败、最小对应卡及原因。齐全时仅报“已交接，等待独立复审”，不写 FX06 PASS。

**首轮 FA10 局部 BLOCK；FINAL-R2 交接补充**：按下卡核对新一轮命令、退出码、三端执行顺序以及 8 张测试追补的实值与失败出口。新候选证据缺失时标明对应命令和最小卡号，不得用首轮 PASS 顶替。交接后由独立复核者接手，Flash 不再回到第 1 步。

**FINAL-R2 · FA10 局部 BLOCK；FINAL-R3 交接补充**：候选 E 的平台顺序已通过，命令、退出码及失败停止纪律仍有缺口。本轮按开工时的 [FA10-B](#fa10-b) 交接，跳过历史 FA10-A。若提前停止，仅交接截至首错的事实，不为填写 FA10 启动未执行的命令。

**FINAL-R3 · FA10 局部 BLOCK；FINAL-R4 交接补充**：本轮只按 [FA10-C](#fa10-c) 的[收尾核对](#r4-compare)确认输入和记录，跳过 FA10-A、B。首错提前停止时不补做未执行的命令。正常交接后不得回到开工卡。

**[FINAL-R4 · 已交接，FA10-C 原局部 BLOCK 已按例外关闭](#r4-decision)**：候选 F 本地和远端验包、Windows → Linux → Android → 原仓库五项输入比对见 `E:/tmp/fr4-ev/RECORD.txt:97–122`。`:123–124` 已清理两份临时对照，原包、受测树、构建和原始证据保留。不得为补记录重建对照目录。只看 [FA10-C 卡尾](#fa10-c-handoff)，不回到开工步骤。

<a id="fa10-a"></a>
### [ ] FA10-A · 首轮交接局部退回，FINAL-R2 第一步

- **问题与证据**：[首轮](#first-review) FA10 未能在可见交接中逐条定位冻结、两端压力名单、Android 符号与摘要等命令及 rc。`E:/tmp/fa-frozen/` 有包和清单，W/L `debug-stress-listing.log` 仅列两项，`E:/tmp/fa-android-ev/fa09-nm-*.txt` 有符号输出，这些都不自带退出码。主 CTest 的 rc 在 `*-ctest.out`、`debug-stress.out`，不要误报为缺失。另有顺序偏差：W `release-full.xml` 起于 17:11:31，L `debug-full.xml` 起于 17:12:09，W `build/native/release/tests/consumer-matrix/Release/df860930/explicit-on/Testing/Temporary/LastTest.log`（相对 Windows 源码根）结束于 17:19。未见交叉污染，不撤销两端运行结果。
- **先查旧交接**：仅查首轮回复和同次原件。已有记录直接转交；找不到则按命令列“缺原件 / rc 未记录”，不按输出倒推、不改原日志、不重跑首轮。保留首轮 BLOCK，缺旧记录不妨碍验证新候选。核对原仓库受测输入与首轮副本，声明新一轮将使用的全新短路径，保留首轮 `<F>`、三端 `<S>/<E>` 和构建产物。
- **本卡完成条件**：交代旧记录可追溯部分、缺项、执行顺序偏差及新目录，确定记录位置再进入 [J03-FA](execution/08-acceptance.md#j03-fa)。此时不打包、不构建，不要求提前得到新候选摘要。
- **新一轮从 FA01 起随做随记，FA10 交接时核对**：按[证据约定](#evidence)，在回复或新证据目录内一份简短纯文本中逐条记 `卡号、平台/配置、cwd、实际命令、真实 rc、原件位置`；标明各平台开始与结束时间及时区。包括冻结、传包核验、解包、版本、配置、构建、`-N`、正式测试、重复、消费者、符号、摘要及最终比对。`--output-log` 不含外层退出码，命令结束立即记录；不得把日志末行、`Passed`、下一条命令的 rc 当作本条 rc。原始输出与记录分开，不写任何记录脚本或机器索引。
- **新 FA10 预期**：每条均能追到本轮命令与退出码，三端同一新摘要、串行无重叠；逐张列出 8 个追补用例在适用平台两配置的实值及日志行，单列失败和未测。首轮与本轮分开，缺新证据则按本页规则报告，不能报齐。交接即停。

<a id="fa10-b"></a>
### [ ] FA10-B · FINAL-R3 第一步：核旧交接、约定逐条记录和停止点

- **问题与证据（P2-03）**：`E:/tmp/fr2-ev/RECORD.txt:74–75` 有 E 摘要，未见 E 完整冻结命令与 rc；`:105,109` 配置参数省略；`:111–112` 多次符号、摘要及最终比对共用 rc。Linux `candidate-check.log` 匹配 E，但 `/root/fr2e-candidate.tar` 复审时已不在。仅转交同次回复或原件，缺失就按条标明，不能补写旧 rc、重传冒充原包或为历史重跑。旧缺件不阻断新候选。
- **失败沿革（执行纪律）**：A `fr2-win-ev/debug-full.log:643–645` G05 首包错，CTest rc=8；B `fr2b-win-ev/debug-full.log:1271` 106/106，缺实值；C `fr2c-win-ev/debug-build.log:40,552` 字符串换行导致构建 rc=1，仍启动 CTest，`debug-ctest.out:1408–1450` 31 项 Not Run、rc=8；D `fr2d-android-ev/fa09-build.log:8–22` G05 窄化，构建 rc=1；E 重新实测。路径均相对 `E:/tmp/`。保留 A–E 的原件和失败现场；本轮遇到 A、C、D 同类失败立即停，不能自己再开候选。
- **第一步做完即进入 C05-FA3**：先按 FA10 的比对方法只读核原仓库受测输入与 E 的 Windows 副本一致，核 E 原包摘要。若已有其他改动或基线不明，停下询问。声明全新冻结、三端源码和证据目录及记录位置；保留旧目录，不接管旧缓存。确认旧记录可追溯项和缺项后进入 [C05-FA3](execution/06-connected.md#c05-fa3)，本步不构建、不打包。
- **从开工到交接的记录格式**：回复或本轮独立证据目录的简短纯文本，手工逐条追加 `时间及时区 | 卡号 | 平台/配置 | cwd | 完整实际命令 | 该条真实 rc | 原始输出位置`。每条执行完先记结果再做下一条，不把多条命令合并成一个 rc，不用省略号、占位符、复述或 `Passed` 代替。原始输出另存，不改原件。不得生成脚本或机器索引。
- **逐阶段核对**：FA01 版本、差异、打包、列包、摘要；各端传输（如有）、校验和解包；FA02–07 配置、构建、名单、正式 CTest、压力、消费者和实际路径的 `readelf`；FA08–09 完整 NDK 参数、编译、链接、符号和摘要。FA09 每对象单独执行 `llvm-nm -C` 和 `cmake -E sha256sum`，共 8 条、8 个 rc。FA10 每端验包、解包与各输入比对逐条记录。前一阶段缺本轮结果，先找同次原件，仍缺即按停止规则报告。
- **新 FA10 交接预期**：同一新摘要、全部比对一致；各平台起止时间及时区可核串行。按[原交接三项](#fa10)列明结果，另附 8 张续卡在各适用配置的日志位置、实际值及非零出口；单列失败、未测、保留和清理。Android 未另获设备授权时仅编译链接，运行写 NOT-RUN。**FA10 后停止，不回到 FA10-B，不自签。**

<a id="fa10-c"></a>
### [ ] FA10-C · FINAL-R4 第一步：一条命令、一个退出码、一份原件

- **P2-04 · 问题与证据**：`E:/tmp/fr3-ev/RECORD.txt:7,18–19` 合并检查或使用占位符；`:42` Linux 建目录、摘要、解包及版本判定只有一次 SSH rc；`:76–77,79` 用内联 `for`、`rc=0 each` 和省略号代替独立比对；`:80` 对照副本又打包。该包摘要相同，未发现混用成绩，但末条命令成功不能证明前面全部成功。`:60–73` 的完整配置与逐对象记录保留。只转交同次已有原件，缺失就标缺，不回填、重跑或清理 R3。
- **开工动作**：检查旧产物和拟用短路径，声明本轮全新冻结、本地与远端源码、证据、对照目录和纯文本记录位置。不要接管旧树。执行 `cmake -E sha256sum E:/tmp/fr3-frozen/candidate.tar` 对照 [R3 摘要](#r3-review)，再按[五项输入](#r4-compare)将 `E:/tmp/fr3-win-src/` 与原仓库分开比对，五项均应 rc=0。基线不明或存在额外变化先停报。确认验包与五个独立结果记录齐全才进入 [J03-FA4](execution/08-acceptance.md#j03-fa4)，现在不执行 FA10 收尾。
- **从第一条命令开始**：在回复或本轮证据目录内的纯文本逐条手记 `时间与时区 | 卡号 | 平台/配置 | cwd | 完整实际命令（含参数和重定向） | 本次真实 rc | 原件路径`。命令结束立即核 rc 和预期，写完该条再发下一条。原始输出按[证据约定](#evidence)分开留存；无输出也记空日志位置或同次终端记录。不从日志末行倒推 rc。缺原件且找不到同次记录，停止。
- **禁用合并执行**：本地和远端都不写循环、内联脚本、管道判分或用分号拼命令；不记 `rc=0 each`、`0/0`、`...`、`<repo>`、花括号展开或伪命令。一次 SSH 只跑一条实际命令；只允许 `cd 实际目录 && 单条命令` 定位 cwd，记录整个调用，定位失败即停。原合同本来就接受多个目标的一条原生命令仍算一条，不能另造批处理。
- **分段检查**：FA01 的版本、冻结、列包、摘要各自留 rc。FA04 结束后才传 Linux 包；传输、建目录、验包、解包、各版本查询分开。每配置按配置 → 构建 → `-N` → 全量逐条执行；压力名单、重复测试、每配置消费者各自记录。FA07 的 ELF 命令用实际路径。FA08–09 记录完整 NDK 参数，FA09 四次 `llvm-nm -C`、四次对象摘要共 8 条、8 个 rc。每阶段结束核记录，无权自行重跑或替换候选。

<a id="r4-compare"></a>
#### FA10-C · 五项输入与 FA10 收尾（不另计步）

**一次比对一项**，固定顺序：① `CMakeLists.txt`，② `CMakePresets.json`，③ `include/`，④ `tests/`，⑤ `third_party/asio/include/`。前两项分别用 `cmake -E compare_files`，后三项分别用 `git -c core.autocrlf=false diff --no-index --exit-code --no-ext-diff --no-textconv`，Linux 目录可分别用 `diff -qr`。每次给出两个真实路径，独立输出和 rc。不要比较 `build/`。

1. 开工五项全同；五张诊断卡改完再比五项，仅第④项按[冻结前规则](#r4-repair)审阅预期差异。两次都保留各自原件。
2. **仅到 FA10 才执行**：按[原交接](#fa10)分别核本地和 Linux 已保留的原包摘要，确认匹配后各解到新的空对照目录。Windows、Android、原仓库可共用同一个本地只读对照。不得从对照目录重新打包，不用重传包替代原包。
3. 先核 Windows 五项，再核 Linux 五项、Android 五项、原仓库五项；每项均与相应对照比。期望 **20 条实际比对命令、20 个独立 rc=0**，不写循环。每组五条核齐再继续；异常只交接至首错，不填写余项。
4. 按[FA10 三项](#fa10)交接，列起止时间及时区、同一摘要、逐条记录与原件位置、[18 个运行位置](#r4-repair)和对应非零出口。实测、自检、静态推演、失败、未测及清理分别写明。Android 仅编译链接，运行 NOT-RUN。仅清理本轮已确认可删的临时对照，保留原包、构建、日志与失败现场。交接即停。

<a id="fa10-c-handoff"></a>
#### FA10-C 卡尾 · 2026-12-22 · 四项偏差已获一次性例外

**[仅候选 F 按例外关闭](#r4-decision)**。以下为原只读交接范围和偏差事实，不再派发。

**范围**：仅核 `E:/tmp/fr4-ev/RECORD.txt` 和手头已有的同次原件。以下四项属于同一张卡，不是四张返工卡。不要执行记录中的命令。只在聊天中回复，不写或移动文件，不运行脚本、构建、测试、打包、比对或清理命令。

1. **第 5 行，证据目录**：R3 基线摘要 rc=0，但本轮输出写到 `E:/tmp/fr3-ev/fa10c-r3-candidate.sha256`。说明实际落点；未发现旧结果被替换，不迁移或删除。以后先建本轮证据目录。
2. **第 55 行，计数管道**：`fa05-linux-filecount.log` 显示 695，`find … | wc -l` 只有外层 rc=0，不能证明 `find` 独立退出码。列明可见输出和缺失项，不从文件数倒推。以后按候选清单核数，不合并命令。
3. **第 108–109 行，比较方式**：Linux 两份根构建文件实际各用 `diff -qr`，各 rc=0，非约定的 `cmake -E compare_files`。`fa10-linux-1-cmakelists.log`、`fa10-linux-2-cmakepresets.log` 与复审核对的摘要支持内容一致，不把命令改写成约定版本。以后仅 Linux 目录可用 `diff -qr`。
4. **第 123–124 行，清理首错**：20 项比对后，本地工作目录仍在对照树内，首次清理 `rc=1 Device or resource busy`；切换目录后重试 rc=0，又清理了远端对照。首次失败仅有括注，未独立记录完整调用且未按首错停止。若手头有首次失败的同次终端记录，只引用原件；没有就标缺，不按重试命令反推。以后先离开对照树，意外失败即停报。

**验证与交接**：按上述四项各回一行 `记录行号｜实际行为及可见 rc｜同次原件或缺项｜影响`。没有独立原件就写“未记录 / 未找到”，不补造。末行说明候选 F 保留、Android 运行 NOT-RUN、未改动或补跑、等待用户裁决。已按此交接则不重复。交接完成不消除偏差，不等于通过；不得自签、继续旧卡或执行 FX07。

**裁决结果**：用户已接受以上四项一次性例外，独立复核者已据候选 F 和原始记录更新[总判定](#r4-decision)。无需再次交接。此后用户已另行明确授权 [FX07](#fx07)，并于 2026-12-22 完成记录。

<a id="fx06-final"></a>
## [x] FX06-FINAL · 独立只读复审，非 Flash 工作卡

**当前结论：[FINAL-R4 候选 F · FX06-FINAL PASS](#r4-decision)**。此前各轮结论不变。

**前置**：独立复核者在新会话只拿合同、冻结候选、命令与原件，不继承执行者结论。先查三端输入一致、全量与压力名单、配置及退出码，核实际运行、失败出口和负例原因。不要在候选上变异或重写证据。缺原件应明确定位，不能因无 FE 索引退回。

**功能复核**：对照主计划 §5 从 `main` 追到生产入口，包括同步/异步、已连接/未连接、单包不等第二包、空队列唤醒、截断、零长包、非法 flags、协程 token、执行器与分配器、分级取消、全双工、轮间关闭和停机。核实异步发起 → socket 实现与 service → 后端操作 → 完成派发 → 回调或协程的实际路径。检查 Release 下非零失败仍有效，不能只看断言数量或 `Passed`。

<a id="checks"></a>
### 17 类反例逐项复核

每项给出 `生产路径 / 触发条件 / 能发现错误的断言及失败出口（文件:行）/ 本轮原始结果位置与实值 / PASS 或 BLOCK`。真实运行、判定器自检、静态推演和获准的实际变异分开；原[定位参考](flash-fix/14-fx06-r7.md#counterexamples)不能作本轮实测。

1. **条数与字节**：C07 代理包 5 字节计 1 条；Windows J09 收 4 字节完成 1 条。
2. **只读首包**：C07、FM03 核整批 payload 和元数据，不只检查计数。
3. **第 65 段**：D08/D10 的 96 段回退、索引 64 地址及长度 2，C07 核 32×3 实收。
4. **代理转换**：D10、C07 两段 2+3，端到端内容 `ABCDE`。
5. **短重载吞条件**：G13 和 `G13.versioned` 由两个不同程序执行，各核 16 次预投和 16 次完成。每个程序的 12 个带条件场景各返回 1 条，4 个无条件对照各返回 2 条；核尾槽及对端第二包。
6. **默认立即重入**：T10 发起栈 0、完成一次，默认和显式执行器位置正确。
7. **提前释放 work**：A02 销毁前、销毁中、销毁后 `stopped` 为 0/0/1。
8. **销毁仍提交**：T11、J07、R08 的适用分支，目标释放、回调 0、槽位哨兵不变。
9. **IOCP 用用户地址**：Windows J07/J09 核 Slot-0 已成功、派发前回调 0；跟到后端实际传入的暂存地址，不能只看事件。
10. **旧操作读新 socket**：Windows J09 旧 A/3、新 B/5、端口不同、尾槽不变，再读 `would_block`。
11. **首轮固定 continuation**：G08 两种配置返回 0/1，各问用户 hook 一次，首轮进度 0。
12. **漏过滤 total**：Q01/Q02 核零进度和一条进度；第二轮确已挂起，total 成功 2，partial/terminal 中止并保留 1。
13. **按 offered 前移**：G02 提供 1024、只消费 3 后偏移 3，完整推进 1024+476。
14. **强制额外分配**：FM01 校准、FM03 的 32/33/32 对照，`zero_extra=1/0/1`。
15. **等长错序**：Q06 逐包检查和收齐 1500；自检能定位重复或交换的 7/3/10。
16. **绕过 immediate**：Q08 复位后的正式操作 `execute_calls`、`inline_calls` 均大于 0，2048 条、条件进度 0 到 2047 逐条递增，`max_depth` 在 1–8 且退出 `depth=0`。不能只看前置探针。
17. **缺少或重复实现 TU**：X04 查真实 0/1/2 份子阶段日志、首个匹配诊断和单份运行，不以 80/80 自检或外层 rc 代替。

**判定**：上述功能、17 类反例、两原生平台双配置与压力、负例、消费者、Android 编译链接和候选证据全部满足，才可给出 `FX06-FINAL PASS`。否则 `FX06-FINAL BLOCK`，退回最小原功能/测试卡或本页平台卡，说明缺失观察点、修复和复核范围，不自动授权改码。Android 无设备的运行例外按 FA08 记录。

**2026-12-21 首轮结论：[FX06-FINAL BLOCK](#first-review)**。保留本卡及 17 类原判据。追补不改变生产合同。

<a id="fx06-final-r2"></a>
### [ ] FX06-FINAL-R2 · 新候选独立只读复审（非 Flash 工作）

仅在新 FA10 交接后执行。先核 [FA10-A](#fa10-a) 新旧记录分离、输入差异仅限四个测试文件、三端同包、串行顺序、命令与 rc。按上方原合同重新核三端及 17 类，逐个追到 8 张追补卡的真实生产调用、触发条件、实值与非零出口。尤其检查错前缀/来源、误消费队列、只传两槽、清尾槽或出错改写字段是否能让测试失败。无权修改或变异原件。分列本次运行、自检、静态推演和未测；旧证据不代签。给出本次 `FX06-FINAL PASS` 或 `FX06-FINAL BLOCK` 及最小退回卡。即使通过也不得自行启动 FX07。

**2026-12-21 · [候选 E：FX06-FINAL BLOCK](#r2-review)**。只退 C05、J02 的断言、8 个场景组的诊断及 FA10 交接与执行纪律。新一轮不重做原功能设计。

<a id="fx06-final-r3"></a>
### [ ] FX06-FINAL-R3 · 新 FA10 后独立只读复审，非 Flash 工作卡

按 [FX06-FINAL 原合同](#fx06-final)及 [17 类](#checks)重新核新候选。先核与 E 的授权差异、唯一冻结包、三端输入和 [FA10-B](#fa10-b) 的命令、rc、串行与失败停止纪律。再查 C05 各组两端长度是否各自从非零哨兵真实写回，J02 仅错一个尾槽的来源或 flags 能否失败，8 卡的日志实值是否来自同一次执行并有非零失败出口。分列实测、自检、静态推演和未测，不改候选，不以历史真机结果代签。按原门槛给出 `FX06-FINAL PASS` 或 `FX06-FINAL BLOCK` 与最小退回卡。通过仍须用户另行授权 FX07。

**2026-12-21 · [FINAL-R3：FX06-FINAL BLOCK](#r3-review)**。原功能和 17 类通过；仅退 P2-01–04 的诊断及交接，不授权改生产或构建。

<a id="fx06-final-r4"></a>
### [x] FX06-FINAL-R4 · 新 FA10 后独立只读复审，非 Flash 工作卡

按 [FX06-FINAL 原合同](#fx06-final)及 [17 类](#checks)复核新候选。核相对 R3 的四文件五函数差异、唯一冻结、三端同包、逐条命令与 rc、串行顺序和 [FA10-C](#fa10-c) 的输入比对。逐场景检查 J03 两个 flags 实参和换源方向，G11 首错后是否虚计，四处字节显示是否能保留 NUL 及其后内容。查原始日志和非零出口，不变异候选；区分实测、自检、静态推演与未测。给出 `FX06-FINAL PASS` 或 `FX06-FINAL BLOCK` 及最小退回卡。即使通过仍须用户另行授权 FX07。

**2026-12-22 · [候选 F 初判：FX06-FINAL BLOCK](#r4-review)**。本次独立复审已完成。五张诊断卡、17 类反例、两原生平台及 Android 编译链接通过。只退 [FA10-C 交接纪律](#fa10-c-handoff)，不退显示格式，不另起候选。

**2026-12-22 · [候选 F 终判：FX06-FINAL PASS](#r4-decision)**。用户接受四项一次性例外后由独立复核者作出，非 Flash 自签。Android 运行仍为 NOT-RUN。

<a id="fx07"></a>
## [x] FX07 · 仅在独立通过且用户另行授权后记录

沿用 [FX07 原卡](flash-fix/07-delivery.md#fx07) 的文档边界。新候选以 `FX06-FINAL PASS` 为前置，不要求 `FX06-R7 PASS`；保留历史失败、未测和限制。未经授权不勾旧卡、不改根 README 的验收状态、不发布或提交。

**2026-12-22 · 已授权并记录**：[候选 F 独立复审通过](#r4-decision)后，用户明确授权执行 FX07。已更新根 [README](../../README.md)、[主计划当前状态](udp-mmsg-extension-plan.md#current-status-2026-12-22)、[执行入口](execution/README.md)、[07-delivery FX07 卡](flash-fix/07-delivery.md#fx07)和本页。仅文档收尾：未改代码、未重建、未补跑、未重冻、未提交或发布；FA10-C 四项一次性例外、历史 BLOCK 与 Android 运行 NOT-RUN 均保留。
