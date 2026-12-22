# FX · 构建反例、跨平台验收和复审

> **2026-12-22 · [FINAL-R4 候选 F：FX06-FINAL PASS](../flash-final.md#r4-decision) · FX07 已授权并记录**。用户仅接受本轮 [FA10-C 四项例外](../flash-final.md#fa10-c-handoff)，并另行明确授权 [FX07](#fx07) 文档收尾。Flash 无待执行卡；未改代码、未重建、未补跑、未重冻。历史 [FX06-R7 BLOCK](#fx06-r7) 保留，不是本轮前置。

> **历史派发**：[FINAL-R3：FX06-FINAL BLOCK](../flash-final.md#r3-review) 后的 [FINAL-R4 原派发单](../flash-final.md#dispatch-r4) 已执行到 FA10。仅供追溯，不重启此前“待执行”的卡。

[执行入口和 FB01 候选规则](README.md) · [原 X01–X09](../execution/08-acceptance.md)。本组不修生产逻辑。FX01–02 只处理构建和验证入口；FX03–05 只在新构建目录取证；FX06 由用户或另一次独立只读审查完成；FX07 只写获准的记录。不要把独立复审解释为可自行启动子代理。

<a id="fx01"></a>
- [ ] `FX01` **G14/X04：可重建的预期编译失败和链接失败** · 前置：FH02、FI03、FI02 · 文件：`tests/CMakeLists.txt`，可新增 `tests/compile_fail/` 小型 CMake 夹具。
  - **问题**：正例可重跑，负例只有手工或本机 build 目录痕迹；任何原因导致失败都算通过会产生假绿。
  - **证据**：[BLD01](../../reviews/2026-12-17-flash-review.md#bld01)，原 G14 只注册 `mmsg_separate_smoke`，B02 已有独立配置与诊断检查范例。
  - **修法**：注册 `mmsg.G14.reject_header_only_src`、`mmsg.X04.reject_missing_src` 两个实际执行的 CTest（超时各 120 秒），用独立子构建目录、相同生成器/平台/编译器/Asio 路径和 C++20。第一项对只含 `<mmsg/impl/src.hpp>` 的最小 TU 用默认 header-only 编译；第二项复用 `tests/consumer/main.cpp`、两个真实实例化 TU，在一致的 `ASIO_SEPARATE_COMPILATION` 下仅移除 `tests/consumer/src.cpp`。先确认配置和所有用户 TU 编译成功，再检查链接结果；可用 OBJECT 目标拆分编译和链接。用相同配置加回唯一实现 TU 作为成功对照。不能污染正常全量构建或递归注册测试。
  - **验证**：跑 G14、两项负例、原 B02 负例和 `<C>` 的两模式。第一项必须命中 `mmsg/impl/src.hpp must not be included when ASIO_HEADER_ONLY is defined`；第二项必须为链接阶段的 unresolved external/undefined reference，保留一条具体 Asio 或 mmsg 实现符号（兼容 MSVC、GNU/Clang 和本地化输出）。配置失败、找不到头、普通语法错误、缺系统库都不是目标失败。
  - **预期**：负例子构建分别在正确阶段、因正确原因失败，其检查程序才返回 0；加回唯一 TU 成功链接运行。父工程不自动注册本库负例。
  - **2026-12-18 · FX06 追补（待修，分两步执行）**：`tests/CMakeLists.txt:323–345,394–424` 在整段输出中分别匹配英文链接错误和任意 Asio 字样，可能把引用者误当缺失符号；通过时未输出命中的符号。`tests/compile_fail/CMakeLists.txt` 只有缺失和单份实现，没有重复实现对照。本次检查的 `asio::io_context::run()` 在用户 obj 中为 `UNDEF`、在 `src.obj` 中有定义，可作符号样例。
    1. **先收紧缺失判定**：复用相同编译器、平台、生成器及适用的工具集，检查配置、用户对象、链接各阶段。逐条提取**未定义符号本身**，MSVC 识别 LNK2001/2019 和修饰名，GNU/Clang 可固定诊断语言再识别 `undefined reference` / `undefined symbol`。不可仅凭引用者、路径或 LNK1120 汇总判通过。把完整输出保存在各自构建目录并打印命中行。单份实现用目标实际路径或子项目 CTest 运行，不猜 `Debug/` 目录。
    2. **再加重复对照**：在独立子构建中另编译一个不同文件名的实现 TU，同样只含 `<mmsg/impl/src.hpp>`，宏与 `src.cpp` 一致。复用同批用户对象；先确认两份实现分别编译成功，再直接把两个对象一起链接。只接受具体 Asio/mmsg 符号的 LNK2005、`multiple definition` 或 `duplicate symbol`，不能把同一文件名写两次让 CMake 去重。注册独立 `mmsg.X04.reject_duplicate_src`（120 秒），不得进入正常消费者或污染默认构建。
    - **验证与预期**：用“系统库符号未定义，但引用函数带 `asio::`”、纯语法错误、只有链接汇总的样本自检，均须拒绝。双端跑 B02 平台负例、G14、G14.reject_header_only_src、X04.reject_missing_src、X04.reject_duplicate_src 及单份实现正例。用户对象相同，0/1/2 份实现分别为缺符号、成功运行、重复符号；三者各留命令、退出码和原始日志。
  - **S53 · 已通过部分（真实构建对照）**：`W/negatives:31–33,151–152` 有 `asio::system_category` 未定义和 `asio::detail::win_tss_ptr_create` 重复。Linux `fx06/tests/compile_fail_jobs/{missing_src,duplicate_src}/build/` 对应同名 `.log:5` 有 `asio::error::get_netdb_category()` 未定义及 `asio::any_completion_executor` 构造函数重复。双端 `missing_src/build/Testing/Temporary/LastTest.log:5,10` 单份实现 `consumer ok`。原始诊断正确，不代表错误原因判定器可靠。
  - [ ] `FX01-R2A` <a id="fx01-r2a"></a>**P1 · 只认发生缺失或重复的符号** · 前置：S53 · 双端 · 仅 `tests/CMakeLists.txt` 生成的公共、missing、duplicate 脚本源码。
    - **问题与证据**：`:392–405,470–476` 先附 `LINE:` 再只筛整行，系统符号的引用函数带 `asio::` 就会假绿。`:561,580–581` 重复诊断也筛整行。`:464` 还可能先排除仅有 `undefined symbol:` 的 Clang 输出。不要编辑 build 下生成副本。
    - **修法**：写一个可返回未命中而非直接退出的 `fx01_match_link(kind,text,out_symbol,out_line)`。按行定位诊断类型，再隔离**被诊断符号**，最后判断其所属命名空间或已知具体实现名。MSVC 仅取 LNK2001/2019 的未解析字段或 LNK2005 的重复字段，保留本地化输出中的修饰名，剔除引用函数、对象路径和项目后缀。GNU/Clang 仅取 `undefined reference to`、`undefined symbol:`、`multiple definition of` 或 `duplicate symbol:` 后的符号，剔除 first-defined、引用位置。不能仅凭参数类型含 asio、汇总或 `ld returned` 通过。只用原行作诊断；正式检查与自检调用同一函数。
    - **验证与预期**：在两个现有 X04 测试内先跑固定字符串自检，不加 CTest 名。拒绝 `LNK2019: unresolved external symbol __imp_WSACleanup referenced in function asio::detail::cleanup`、仅路径含 mmsg、非 Asio 重复、语法错、LNK1120、缺失/重复互换；接受两平台各一条真实缺失和重复样本。每条打印期望、判定、提取的符号；跑 G14、G14.reject_header_only_src、X04.reject_missing_src、X04.reject_duplicate_src 和 B02 平台负例。0/1/2 份实现仍须分别为目标缺失、正常运行、目标重复。
  - [ ] `FX01-R2B` <a id="fx01-r2b"></a>**负例子工程沿用父构建参数** · 前置：FX01-R2A · 双端 · `tests/CMakeLists.txt`、必要时 `tests/compile_fail/CMakeLists.txt`。
    - **问题与证据**：`:329–366,503–512,515–527` 子配置只传生成器/平台，构建和 CTest 写死 Debug；Linux `fx06/tests/compile_fail_jobs/missing_src/build/CMakeCache.txt:28` 构建类型为空。Ninja 的 `--config Debug` 不能代替配置时设 build type。
    - **修法**：给三项夹具统一传当前配置及父工程的生成器、适用的平台/工具集/生成器实例、Asio 和工具链信息。单配置显式传相同的 C++ 编译器绝对路径、`CMAKE_BUILD_TYPE`；VS 通过相同实例、`-A`、非空 `-T` 选择工具集，核对实际 compiler ID/版本，不混塞 Ninja 参数。构建和正例子 CTest 使用传入配置。逐阶段保存命令、退出码、完整输出；不得复用不同配置缓存。
    - **验证与预期**：全新目录重跑上卡集合，逐项核对父子编译器/配置/平台、C++20、路径和宏，用户 TU 与两实现 TU 必须先编译成功，不能把配置错误当预期链接失败。header-only 错引命中原 `#error`，单份实现子 CTest 输出 `consumer ok`。保留 120 秒超时。
  - **[R2-53](09-fx06-r3.md#r2-53) · FX01-R2B PASS，FX01-R2A 退回**：`W:964–965,989–992,1015–1018`、`L:986–989,1012–1015` 子工程实际使用父编译器及 Debug 配置，0/1/2 份实现分别为库符号未定义、`consumer ok`、库符号重复。保留构建、命令透传及分阶段检查；只修判定与自检。
  - [ ] `FX01-R3A` <a id="fx01-r3a"></a>**P1 · 区分符号本身与参数、返回类型和引用者** · 前置：[R2-53](09-fx06-r3.md#r2-53) · 双端 · 仅 `tests/CMakeLists.txt` 中生成 X04 共用判定和自检的源码，不改生成副本。
    - **问题与证据**：`:336–342,350–388,400–444` 只要签名内出现 `asio::` 等就可命中。静态反例：`undefined reference to 'app::send(asio::io_context&)'`、`LNK2019: unresolved external symbol "void __cdecl app::send(class asio::io_context &)"` 都属于 app；本地化后缀还会让裸系统符号后面的 Asio 引用者入选。另有实测缺陷：`:467–505` 将含 `';'` 的语法样本装入 CMake 列表，`W:975–976,981–982,988`、`L:973` 出现碎片样本，`15/15` 不是有效覆盖数。
    - **修法 1**：保留 `fx01_match_link(kind,text,out_symbol,out_line)` 为唯一入口。按诊断码/前缀隔离目标字段；MSVC 从 LNK 码后的目标位置解析，不在整行搜第一个引号，不能用后续引用者兜底。GNU/Clang 保留含空格签名。只接受**声明实体**的限定名以 `asio::` 或 `mmsg::` 起始，或与已验证的库实现符号精确匹配；修饰名也只能认实体所属部分。可用已核实实现名白名单并锚定目标字段，避免自行实现通用 C++ 解码。无法确认归属则本行不命中，继续查后续行。不要在参数、模板实参、返回类型或对象路径中搜子串。
    - **修法 2**：固定样本用显式 `fx01_expect(kind,id,expected,"${text}")` 调用或只遍历样本 ID，文本全程作为单个带引号参数传递；按换行切分真实输出时也要保留字面分号。每个 `(kind,id)` 计一次，记录完整输入、命中行与符号、期望和判定；正例还要比对命中的实体，不只验非空。任一不符 `FATAL_ERROR`。
    - **验证与预期**：两个 X04 都喂 MSVC、GNU/Clang 样本：上面两例、仅返回类型含 Asio、非库重复定义、裸 `__imp_WSACleanup` 加本地化引用者、路径、汇总、带分号的语法错、缺失/重复互换均拒绝；两平台真实缺失与重复应分别接受，混合多行只报正确那行。每种判定的语法样本仅一条，不得再有 `before '}'` 碎片。双端新目录跑 G14、G14.reject_header_only_src、X04.reject_missing_src、X04.reject_duplicate_src 和本端 B02.compile_fail_disable_iocp 或 B02.compile_fail_disable_epoll，保存 0/1/2 TU 的阶段命令、退出码和符号，结果仍同 R2。
  - **[R3b](10-fx06-r4.md#r3b) · FX01-R3A 真实构建通过，符号归属退回**：`W:1067–1071,1125–1129`、`L:1070–1074,1151–1155` 两个 X04 自检各 44/44，实际 0/1/2 TU 缺符号、`consumer ok`、重复符号均正确。分号不再拆样本，父子环境与现有对照保留。以下反例为静态推演，尚未运行。
  - [ ] `FX01-R4A` <a id="fx01-r4a"></a>**P1 · X04 只认已核实的完整实现符号字段** · 前置：[R3b](10-fx06-r4.md#r3b) · 双端 · 仅 `tests/CMakeLists.txt` 内生成 X04 共用判定和自检的源码；不改生成副本、子工程、消费者、目标或测试名。
    - **问题与证据**：`:342–398` 在第一个 `(` 前按空白取末词。`undefined reference to 'void app::send<int, asio::io_context>()'` 提取 `asio::io_context>`，却通过命名空间前缀检查。`:459–460,467–468` 只取 lld 首词，`undefined symbol: asio::io_context& app::context()` 会误收返回类型；重复诊断同理。`:509` 的 `g_app_return` 实际只有 `app::category()`。两类错误都会让无关链接失败被当成目标负例。
    - **步骤 1 · 先补对照**：在 `fx01_self_check` 沿用 `fx01_expect`。分别构造 GNU 引号内的上述模板签名（`undefined reference to` / `multiple definition of`）、MSVC 引号内同类 `void __cdecl app::send<int, class asio::io_context>(void)`（LNK2019 / LNK2005）、lld 无引号的上述返回类型（`undefined symbol:` / `duplicate symbol:`）。六条各在相应 kind 下单独拒绝，再各接一条同 kind 真库诊断，必须只返回第二行的完整目标字段及准确实体。为两个 lld 前缀各留一条独立正例；再验库名前后多字符、只有参数/引用者含库名均拒绝。所有文本按一个带引号参数传入，保留原 44 对照；新 ID 唯一。先重新配置，让新样本在旧函数上暴露误收，保存首次 `MISMATCH`，不改生产代码制造 RED。
    - **步骤 2 · 隔离字段**：保留 `fx01_match_link(kind,text,out_symbol,out_line)` 为正式和自检唯一入口。逐行先分 kind；GNU 取完整带引号目标，MSVC 只取诊断码及已识别语言前缀之后的目标（含引号内空格，裸名不得跳到后面引用者），lld 取冒号后完整单行目标并去外围空白/成对引号，不能只取第一个词。无法隔离则跳过该行。保留原行、字面分号，命中第一条有效行才返回；两输出在未命中时都为空。
    - **步骤 3 · 严格映射**：用小型显式映射 `完整目标字段 → 实体限定名` 替换 `fx01_symbol_entity` 的末词猜测与 `fx01_entity_belongs` 的宽前缀兜底。逐项 `STREQUAL`，比对包含返回类型、调用约定和参数的完整已知拼写；修饰名也只能按核实过的完整符号处理。没有映射就继续下一行。禁止对整段日志查子串、解析任意 C++ 模板、用 `app::` 黑名单或按样本 ID 特判。实际链接未找到已核实符号时非零退出并保存原诊断；不要从当前待判输出自动学习白名单。
    - **映射来源**：保留 `:503–504,516–517,567–570` 四个既有正例的精确字段。还要从 `W:1070,1128`、`W/release-fx01.log:88,146` 取 `system_category`、`win_tss_ptr_create`、`ip::address::address` 的完整签名；`L:1073,1154`、`L/release-fx01.log:111,192` 分别有 `get_netdb_category()`、`any_completion_executor` 无参构造、`top_of_thread_call_stack()` 和 `config_service::shutdown()`。这里的简称不是匹配模式。lld 正例可复用已核实的完整 GNU 签名。按字段识别，不锁死诊断顺序或路径。
    - **验证与预期**：`fx01_expect` 对负例验两输出为空，正例及混合例验实际符号、实体、命中原行与独立期望相等；不能用待测提取函数生成期望。每例打印 kind/id、完整输入、期望和实际，错一项即 `FATAL_ERROR`。双端新建 Debug/Release 目录按 [X04 五项命令](10-fx06-r4.md#capture) 配置、构建、`-N`、`-V`。两个 X04 各自跑齐全部样本，逐个 `(kind,id)` 核对，不写死旧汇总。实际用户 TU 先编译成功，0 份缺实现、1 份子 CTest `consumer ok`、2 份重复实现；各留真实命中行、阶段命令、退出码，G14 和禁后端负例仍因目标原因通过。
  - **[R4-53](11-fx06-r5.md#r4-53) · FX01-R4A 完整符号映射通过，退回 MSVC 诊断分类与本地化**：`build/r4-fx01-red/red-missing.log:63–73` 实测旧函数误收模板末词。`W:1112–1117,1144–1148,1234–1238`、`L:1114–1119,1146–1150,1259–1263` 两个 X04 各 70/70，实际 0/1/2 TU 因目标缺失失败、`consumer ok`、因目标重复失败。保留白名单、分号、多行和子工程，以下反例是静态推演。
  - [ ] `FX01-R5A` <a id="fx01-r5a"></a>**P1 · 一次解析 MSVC 诊断码和目标，排除路径串码，支持中文缺失前缀** · 前置：[R4-53](11-fx06-r5.md#r4-53) · 双端 · 只改 `tests/CMakeLists.txt` 内 X04 共用脚本源码及其自检，不改生成副本。
    - **问题与证据**：`:421–431` 用整行有无 `LNK2019/2001/2005` 判断 kind，`:380–394` 又接受任意 `LNK20xx:` 提取字段。给 `W:1237` 的真实 LNK2005 行仅把项目路径改成 `E:\LNK2019\x.vcxproj`，missing 也会收到白名单中的 `win_tss_ptr_create`。反方向同理。`:384–391` 仅剥离英文前缀，中文 `无法解析的外部符号 "…"` 会取到中文词而非目标；`:468` 只有中文负例。不是本次真实构建失败。
    - **先做 RED**：继续用 `fx01_expect`，先加入 `missing:path-2019-on-2005`（真实重复行，项目目录含 LNK2019，期望两输出空），重配、构建并跑 `^mmsg[.]X04[.]reject_missing_src$`，保存首次 `MISMATCH` 的实际字段、行和退出码。不修改真实路径或故意改坏库。
    - **修法**：将 `fx01_msvc_target` 改为 `fx01_msvc_target(line,out_code,out_field)`，默认两输出空。从 MSVC 诊断头提取一次 `LNK` 加四位数字及同一冒号后的余串；限定在 `对象或 LINK : error/错误 LNKxxxx:` 的诊断位置，允许常见构建序号、空白与 Windows 盘符。立即保存捕获，不再从整行、引用者或项目后缀搜码。`fx01_match_link` 只把该 code 的 2001/2019 分给 missing、2005 分给 duplicate，未知或异类直接跳过本行，不借下一字段兜底。GNU/lld 仍从各自诊断入口解析，不能因路径带 LNK 字样改走 MSVC。
    - **目标字段**：仅在未解析诊断的余串起始去掉已知英文 `unresolved external symbol` 或中文 `无法解析的外部符号` 与周围空白；保留直接以引号开始的字段。重复诊断取码后首个目标。不从裸系统符号跳到后面带引号的引用者。继续交 `fx01_known_entity` 精确匹配，返回原始命中行和完整字段。不要放宽为命名空间前缀或跳过本地化自检。
    - **对照清单**：原 70 个 `(kind,id)` 保留，另加以下 10 个，各一次。拒绝 `missing:path-2019-on-2005`、`duplicate:path-2005-on-2019`、`missing:path-2019-on-2099`（未知码后仍给已知字段）、`missing:path-only-no-code`（只有文件名含码）、`missing:zh-system-referrer`（裸系统目标、引用者为已知完整字段）。接受 `missing:zh-2019`、`missing:zh-2001` 的 `system_category`、`duplicate:zh-2005` 的 `win_tss_ptr_create`，字段来自 `W:1147,1237`。`missing:mixed-wrong-code`、`duplicate:mixed-wrong-code` 首行分别用前两个反例，次行才是真正同类诊断，精确比较第二行、字段和实体。若样本在 CMake 转义或本地编码中损坏，修输入表示，不能改期望。
    - **验证与预期**：按[R5 单卡命令](11-fx06-r5.md#capture)双端 Debug/Release 各跑五项。每个 X04 进程独立输出原 70 + 新 10 个唯一键，拒绝时两输出为空，正例逐字段一致，否则 `FATAL_ERROR`；不能只验汇总。每配置用户 TU 编译成功，0/1/2 TU 子进程分别非零/0 且 `consumer ok`/非零，外层五项均成功。保留阶段日志，把完整样本 ID 和期望清单交 [FE02-R5](12-evidence.md#fe02-r5)。中文合成样本记为自检，不宣称切换了真实工具链语言。
  - **[R5-53](13-fx06-r6.md#r5-53) · FX01-R5A 真实构建与诊断函数 PASS，两个样本输入 BLOCK**：`build/r5-fx01-red/red-missing.cmd.log:97–106,123` 有修复前误收和 rc=8；`W:1149,1161–1165,1263–1267`、`L:1163–1167,1288–1292` 修后路径串码被拒，各进程 80/80，0/1/2 TU 结果正确。保留 `fx01_msvc_target`、`fx01_match_link`、白名单、目标及父子配置。以下只纠正样本；0 和 2 份实现的链接失败均符合预期。
  - [ ] `FX01-R6A` <a id="fx01-r6a"></a>**P1 · 只换两条 X04 拒绝样本的输入** · 前置：[R5-53](13-fx06-r6.md#r5-53) · 双端 · 只改 `tests/CMakeLists.txt` 的 `fx01_self_check` 中以下两个 `set`，不改生成副本、解析器、ID、期望或注册。
    - **问题与证据**：`:615,623` 的 `missing:path-2019-on-2099` 只有未知诊断码，没有带 LNK2019 的路径。`:617,625` 的 `missing:zh-system-referrer` 重复旧 `m_wsacleanup_localized`；`cleanup` 不在 `:341–373` 白名单，即使误读引用者也会拒绝。先对照 `W:1077,1151,1153` 留下两个输入缺口；原判定器已经能拒绝它们，不人为制造 RED。
    - **修法 1**：保留 `m_path_2019_on_2099` 的 `: error LNK2099:`、英文缺失前缀、已知 `system_category` 完整字段和原引用者，末尾追加与 `m_path_2019_on_2005` 同样转义的项目后缀。最终 `input` 原文应以 `[E:\LNK2019\x.vcxproj]` 结束，LNK2019 只出现在路径中。
    - **修法 2**：保留 `m_zh_system_referrer` 的 `LNK2019: 无法解析的外部符号 __imp_WSACleanup，函数`，把后面的引用者换成 `m_zh_2019` 中的 `"class std::error_category const & __cdecl asio::system_category(void)"` 及其对应修饰名，保留中文尾句。引号只包引用者，裸系统目标不变；旧 `m_wsacleanup_localized` 不动。
    - **验证与预期**：按[R6 单卡命令](13-fx06-r6.md#capture)双端 Debug、Release 新目录各跑五项。每个 X04 块单独读两条 `input`，核对码、路径、裸目标、完整引用者和字符未损坏；`expected_entity/expected_symbol/expected_line/actual_symbol/entity/line` 均空、`result=match`。仍为 80 个唯一键，其他 78 个输入不变；0/1/2 TU 子阶段非零/0 且 `consumer ok`/非零，外层 5/5。交出两条完整实值及所在行给 [FE02-R6](12-evidence.md#fe02-r6)。若新输入暴露正式判定错误，保存首错停卡，不改期望。
  - **[R6-53](14-fx06-r7.md#r6-53) · FX01-R6A PASS**：`tests/CMakeLists.txt:615,617,623,625`，`W:1151,1153,1253,1255 L:1153,1155,1278,1280`。未知码 2099 的路径含 2019；中文目标为裸 `__imp_WSACleanup`，已知 `system_category` 仅作引用者。双端 Debug/Release 共 8 个块各 80/80，逐块对照 R5 只有指定两个输入变化。真实 0/1/2 TU 分别缺失、`consumer ok`、重复。第 17 类反例已通过，不派夹具续卡；索引退 [FE02-R7](12-evidence.md#fe02-r7)。

<a id="fx02"></a>
- [ ] `FX02` **X08：消费者隔离和两种模式去重计证** · 前置：FX01 · 范围：`tests/consumer/CMakeLists.txt`、`tests/consumer/` 下的复验命令或 CMake 脚本。
  - **问题**：两个 header-only 目标是同一构建方式，不能把 3 个通过进程写成三种模式；缺少父工程四组合的可复现检查。
  - **证据**：[BLD02](../../reviews/2026-12-17-flash-review.md#bld02)，`tests/consumer/CMakeLists.txt:4–47`。
  - **修法**：保留现有目标名与 CTest 名，注明 `consumer.loopback` 是重复的默认模式冒烟，按 header-only 和 separate 两种独立模式归档。父工程仍只通过 `add_subdirectory`、链接 `mmsg::mmsg` 获取要求，检查父标准仍 17、测试开关不变、无子项目测试或目标泄漏。分别新建 `default-on/default-off/explicit-on/explicit-off` 四目录；显式目录传 `-DMMSG_ASIO_INCLUDE_DIR=<同版绝对include路径>` 并记录实际解析路径及 Asio SHA。
  - **验证**：按入口消费者命令分别配置、编译，OFF 使用 `-DBUILD_TESTING=OFF`。对四目录执行 `ctest --test-dir <C> -C Debug -N`，检查没有 `mmsg.*`；ON 跑全部消费者，OFF 仅确认 0 项和目标仍能构建。查构建命令或项目文件确认消费 TU 至少 C++20、宏一致，只有 separate 包含实现 TU。
  - **预期**：四种配置均成功、没有子项目测试，ON 两种构建模式都运行，OFF 不记运行 PASS。不得靠父工程全局改成 C++20 或额外 include 路径修复。
  - **2026-12-18 · FX06 追补（待修，接 FX01）**：`tests/consumer/verify_matrix.cmake:171–241` 的 `seen_separate` 表示“至少一组有宏”，不是“每组都有”；`src.cpp` 也只查存在。脚本开头的命令示例把 `-D` 放在 `-P` 后面；`:73–75,96–105` 实际固定 Debug，不能用目录名证明 Release。
    - **补修**：逐个 C++ compile group 验证 C++20 或更高、`ASIO_STANDALONE` 及 separate 宏与目标模式吻合，按 `compileGroupIndex` 关联每个实际消费 TU。按规范化路径逐项计数：指定实现 `tests/consumer/src.cpp` 在 separate 恰 1 次，两个 header-only 均 0 次。打印出错目标、组、源文件和实际宏。修正示例为 `cmake -DBASE_DIR=<C> -DGENERATOR=Ninja -P tests/consumer/verify_matrix.cmake`；VS 的生成器和 `-DGENERATOR_PLATFORM=x64` 也须置于 `-P` 前。
    - **验证与预期**：分别给判定器输入两编译组中仅一组有宏、实现数 0/2、header-only 混入实现，全部拒绝；四个真实目录重建后 ON 各 3 进程、2 种模式，OFF 各 0 测试。Release 另用独立目录和显式配置构建、运行，留存实际可执行路径；不得将 Debug 日志改名作证。
  - **S53 · 已通过部分（真实矩阵）**：Windows `build/fx06b-consumer-{debug,release}.log`、Linux `build/fx06-consumer-{debug,release}.log` 各 `:6,15,24,33`，两组 ON 各 3 个进程、两种模式，OFF 各 0 项。Release 的 `default-on`、`explicit-on` 各自 `Testing/Temporary/LastTest.log:5,21,37` 为真实执行路径，`:10,26,42` 为 `consumer ok`；VS 有 `Release/`，Ninja 的缓存确为 Release。保留原命令和配置选择。
  - [ ] `FX02-R2A` <a id="fx02-r2a"></a>**P2 · 用一个目标级函数核对所有 TU** · 前置：FX01-R2B · 双端 · 仅 `tests/consumer/verify_matrix.cmake`。
    - **问题与证据**：`:87–98` 忽略 `NAME=VALUE`，`:389–412` 仅按 basename 查三只用户 TU，在全部 sources 而非已验证的编译组里数 `src.cpp`，漏掉实现未参与编译的情况。
    - **修法**：提取 `fx02_validate_target(name,target_json,source_root,out_error)`，错误返回原因，由调用端决定是否 `FATAL_ERROR`。按源根规范化绝对路径，逐一验证所有 C++ 组标准与宏；按宏名精确解析 `NAME` 和 `NAME=VALUE`，以 Asio 的 `defined` 语义判断，`=0` 也算已定义。用 `sources[i].compileGroupIndex` 与 `compileGroups[g].sourceIndexes` 交叉核对。`main.cpp`、两个实际实例化 TU 和 separate 的指定 `src.cpp` 均须在正确路径且被有效组覆盖；非编译附属文件不要当 TU。实现源在源列表及已验证编译项中 separate 都恰 1，两个 header-only 都为 0；先计数再去重。
    - **验证与预期**：按脚本开头命令跑 Debug 四目录。打印目标、组号、实际宏、源文件、源/编译两种实现数和 artifact。三目标依次为 `0/0、0/0、1/1`，父工程仍 C++17，无子测试泄漏；保留真实 CTest 与配置检查。
  - [ ] `FX02-R2B` <a id="fx02-r2b"></a>**目标级坏样本与双配置矩阵** · 前置：FX02-R2A · 双端 · 仅同脚本 `fx02_self_check` 及其测试数据。
    - **问题与证据**：`:123–169` 只测单组和 `count_impl` 能算出 0/1/2，没有证明目标判定会拒绝错误组合。
    - **修法**：构造最小可用的双组 target JSON，先证明正常 separate 和两个 header-only 可接受；每次只变一项，送入 R2A 的正式函数，核对**拒绝原因**。样本必须覆盖仅第二组缺宏、C++17、实现数 0/2、仅列源不编译、header-only 混入实现或 `ASIO_SEPARATE_COMPILATION=0`、同名异路径。为合法 `ASIO_STANDALONE=1` 加正例。不能用坏 JSON 解析异常冒充拒绝。
    - **验证与预期**：自检在真实目录配置前执行并逐条打印结果，意外接受/拒绝立即非零。每端分别用新目录跑 `-DCONFIG=Debug`、`-DCONFIG=Release`，所有 `-D` 在 `-P` 前；两配置各四组，ON 各 3/3、OFF 各 0 但构建目标存在。保留实际运行路径和父工程缓存。
  - **[R2-53](09-fx06-r3.md#r2-53) · FX02-R2A PASS，FX02-R2B 退回**：双端 `consumer-{debug,release}.log` 的自检与四组合运行可查；`:22,25,31` 已覆盖实现 0/0、2/2 和 header-only 混入实现。真实目标已检查两种计数，保留正式判定和配置选择。
  - [ ] `FX02-R3B` <a id="fx02-r3b"></a>**P2 · 直接覆盖 separate 仅列出 src.cpp、未编译的分支** · 前置：R2-53 的目标校验函数，独立于 FX01-R3A · 双端 · 仅 `tests/consumer/verify_matrix.cmake` 的自检、测试数据和计数输出。
    - **问题与证据**：`:496–503` 从 `consumer_header_only` 删除 `main.cpp` 的覆盖，双端 `consumer-release.log:28` 拒绝原因确为 `main.cpp`。只到 `:267–296`，没有进入 `:298–313` 的 separate `sources=1 compiled=0`。现有样本作为用户 TU 对照保留。
    - **修法**：从已通过的双组 `consumer_separate` JSON 复制一份，按规范路径确定指定 `src.cpp` 的 source index。保留该源条目，单独从所属组 `sourceIndexes` 去掉它；三个用户 TU、两组标准、宏、artifact 不动。复用 `fx02_validate_target`，断言错误含 `consumer_separate`、指定路径、`sources=1 compiled=0`，任何其他原因都算自检失败。正例仍为 `1/1`；在同函数已有计数点打印实际覆盖路径和两个数，不另算一套。
    - **验证与预期**：先跑脚本自检，确认原 `main.cpp` 例和新增 `src.cpp` 例命中不同原因，0/2、缺宏、同名异路径等仍在。按[双配置命令](09-fx06-r3.md#capture)复建双端四组合，三目标计数依次 `0/0、0/0、1/1`，ON 各 3/3，OFF 各 0 且目标可构建；核对真实配置和执行路径。
  - **[R3b](10-fx06-r4.md#r3b) · FX02-R3B PASS**：`tests/consumer/verify_matrix.cmake:511–554`，双端 `consumer-{debug,release}.log:36,39–40` 区分 `main.cpp` 未覆盖和 separate `src.cpp` 的 `sources=1 compiled=0`。Windows `:61`、Linux `:60` 均 16/16。两配置的四目录、真实路径和 ON 3/3、OFF 0 均已核实。保留脚本，只在新候选复跑。

## 冻结候选后再分平台

FB01 的清单覆盖所有实际参与构建的文件，包括新夹具。先核对各组改动已在同一工作树中，再生成一份最终清单；没有 Git 提交时不得以分支名代替清单。各平台对照同一候选，缺少另一端时可先取本端证据，后续若改源码必须重验受影响的平台。FX03/04 的前置列出各分支末卡，**递归包含它们的前置**。FX05 需要 FI05 的代码已进入候选，不要求先获得 Linux 运行结果；Android 的链接结果也不代签 FI05 的 Linux 运行验收。下列命令的路径占位符先替换，使用空的新目录，不删除旧产物。

<a id="fx03"></a>
- [ ] `FX03` **X05：Windows x64 IOCP 干净复验** · 前置：FH04、FL06、FJ04、FJ05、FJ06、FQ03、FQ04、FQ05、FM03、FM06、FM07、FX02（含 FI04）。
  - **问题**：之前的 98/98 和旧二进制重跑不能证明修复后的候选。
  - **证据**：[BLD03](../../reviews/2026-12-17-flash-review.md#bld03)，旧 `default`、`x05` 和 `consumer2` 目录只作对照。
  - **修法**：在 VS 2022 x64 C++ 环境，按入口 `cmake -S . -B <B-win> -G "Visual Studio 17 2022" -A x64 -DBUILD_TESTING=ON`，构建 Debug，执行 `ctest -N` 和完整 CTest；另按 FX02 复建消费者。记录 MSVC 版本、Windows SDK、实际生效的 `_WIN32_WINNT`、IOCP 宏、构建配置及候选。宏值由同参数的编译探针或实际预处理证据确认，不猜测操作系统版本。
  - **验证**：核对 W/I、J06–09 的 Windows 子场景、C09、T、G13.versioned、G14/X04 负例、Q01–08 都实际执行，抽查 Slot-0 旧包和回调日志。按 FM06/07 各重复 20 次。记录所有测试名、实际总数及失败输出，另在优化配置复跑 T03、Q05 和两种消费者。
  - **预期**：本平台必测项无漏跑、失败、跳过或超时；负例诊断正确，两个消费者模式均成功，给出可复核日志路径。没有固定要求仍等于 98。
  - **2026-12-18 · FX06 追补（重新取证，不改源码）**：旧 `build/fx03-full.log` 是 105/105；独立复跑旧二进制 Debug 102 项、消费者 6 个进程、Release 抽查 26 项及 Q06/Q08 各 20 次均通过。`build/fx03-spotcheck.log` 只有通过行，没有 Slot-0 观测值。以上仅作旧候选对照。
    - **前置与工作**：完成[本轮派发清单](README.md#fx06-followup)的共享、Windows 和构建补修，重新冻结后用新目录执行原卡。除全量日志外，单独以 `-V` 保存 J07/J08/J09、I06、G08、T11、Q02、Q05、FM01/03/05 及三项 G14/X04 负例的具体输出。保留 Q06、Q08 各 20 次明细和 Release 的真实配置、命令、路径。
    - **预期**：能分别定位 Slot-0 正常派发、未派发销毁、同对象重开、无事件早退四种场景；失败可追溯到子场景和实值。对照 `ctest -N` 与真实名称逐项核验，新增负例后不能沿用旧总数。仅有 `Passed` 行不满足观测要求。
  - **S53 · Windows 运行 PASS，交付证据 BLOCK**：`build/fx06-win-listing.txt:109` 与 `W/full:215` 为 106/106，逐名一致，无跳过/超时。`W/q06-repeat`、`W/q08-repeat` 各 20 次进程通过；Release T03、Q05 都运行，`build/fx06-release/Testing/Temporary/LastTest.log:25` 有 Q05 实值。`build/fx06-evidence.txt:21` 的 `7 registered` 是索引错误，不回写历史日志。
  - [ ] `FX03-R2` <a id="fx03-r2"></a>**Windows · 新候选完整取证** · 前置：[FB01-R2](README.md#fb01-r2) · 只建新目录及生成证据，不改受测源码。
    - **问题与证据**：S53 的 `full` 只列状态，`fb01` 的 T/S/Q 程序与 `fx06-win` 相应 exe 摘要不同；不得拼接旧运行值。
    - **修法**：核对新清单，VS 2022 x64 新配 Debug/Release，按原卡确认 SDK、实际编译器及宏。执行[共用留档步骤](08-fx06-r2.md#capture)，保留完整 `-V`、独立重复、消费者两配置、负例子项目日志及实际路径。额外索引 I06 的实际代理调用行和输出、J07 三组、J08 两组、J09 派发/重开，不能用 ready 代替 Slot-0。
    - **验证与预期**：按 `-N` 和实际执行名集合逐项比对，既有注册结构应 106 项，缺项、重复、跳过、超时或新增未解释均阻塞。每条必需观测有文件和行号，T03/Q05 Release 与消费者来自真实 Release 路径。运行与证据分别判定，不自签 FX06。
  - **[R2-53](09-fx06-r3.md#r2-53) · FX03-R2 运行 PASS，取证退回**：`W/listing.log:109` 与 `W:1022` 为 106/106，`W/INDEX.txt:10` 却写 `listing: 7`。Q06/Q08 各 20 份实值、Release T03/Q05 与消费者均已核实。不是漏跑；不要回填旧日志。
  - [ ] `FX03-R3` <a id="fx03-r3"></a>**Windows IOCP · 重跑并从实际名单生成索引** · 前置：[FB01-R3](README.md#fb01-r3) · 新构建和证据目录，不改受测输入。
    - **问题与证据**：除上述索引错误，`W/build.log:44,66,70`、`W/release-build.log:44,66,70` 均有 C4477；旧程序不能证明 R3 修复。旧汇总也无法直接追到各子场景的命令和退出码。
    - **修法**：按原 FX03 和 [R3 留档规则](09-fx06-r3.md#capture)新建 VS 2022 x64 Debug/Release、两套消费者目录，保留首构建及探针。以 CTest 名单中的完整 `mmsg.*` 名作键，比对全量执行集、重复项和总数，索引由本次实值生成。单列 3 个首错索引、I06 排空、J07–09 的自检与实际轨迹、FM05 退出分支、G13 两种目标、Q06 步长、X04 正反例与消费者 `1/0` 样本。
    - **验证与预期**：清单前后一致；Debug 106 项逐名一致，零漏项/重复/失败/跳过/超时。两配置检查三处 C4477 已消失且实值均为 `-1`，Release 另复跑 D08/D10/C07 和原 T03/Q05，核对 `Release/*.exe`。Q06、Q08 分别独立 20 次。新索引的每条结论须能反查原始命令、退出码、日志行；索引与名单不符即 BLOCK。
  - **[R3b](10-fx06-r4.md#r3b) · FX03-R3 运行 PASS，取证退回**：`W/listing.log:109`、`W:1132` 名单和执行 106/106；每例 20 次压力、Release 抽查与消费者均通过，首构建无 C4477。未找到同候选的独立 IOCP 宏探针或等效预处理记录；不据此断言后端选错。
  - [ ] `FX03-R4` <a id="fx03-r4"></a>**Windows x64 · 保存实际编译宏并逐场景核对索引** · 前置：[FB01-R4](README.md#fb01-r4) · 只写全新构建、探针和证据目录，不改输入或旧索引。
    - **问题与证据**：`W/INDEX.txt:30` 将 10 个测试合在一行，`W:355–358` 属 J08，不能证明 J09。J07 销毁在 `W:340–341`，J09 的派发和重开在 `W:372–375`，均未准确列出。旧 `fx06-probe` 不对应 R3b。
    - **修法 1**：按原 FX03 与 [R4 取证步骤](10-fx06-r4.md#capture) 全新 VS 2022 x64 配置。保留实际 MSVC、SDK、生成器实例、首构建输出和受测 IOCP 目标的编译参数。只在新证据目录生成最小探针，按该 TU 相同头顺序、编译器、架构、标准、include 与宏编译或预处理；保留探针源码、实际命令、输出和退出码。不额外定义预期宏。记录 `_MSC_VER`、`_MSVC_LANG`、`_WIN32_WINNT` 实值，按 defined/undefined 检查 `ASIO_HAS_IOCP`、`ASIO_MMSG_BACKEND_IOCP`、`ASIO_HEADER_ONLY` 已定义和 `ASIO_DISABLE_IOCP` 未定义。对照原平台 `1944/202002/0x0601`，差异先解释，不能靠目录名推断。
    - **修法 2**：按[索引验收](10-fx06-r4.md#index)逐行生成。按 `Start …: mmsg.…`、测试编号、命令参数圈定进程，再取该区间内的实值。分别索引 I06 每个样本/移交/排空，J07 阴性/阳性/销毁，J08 早退/发起/正常，J09 五个自检/派发前后/重开前后。禁止把 J08 打印的 `J09 [slot0-selfcheck]` 计入 J09。单列宏记录、两配置诊断、新 D10 两组和每个 G13 正式预投、X04 自检与实际链接。
    - **验证与预期**：验签前后一致，Debug 106 个名称逐一相等，无漏跑、重复、失败、跳过或超时；Q06/Q08 各 20 份、Release T03/Q05、D08/D10/C07、五项构建对照及双配置消费者有可读实值。`Release/*.exe` 路径正确，三处索引仍 `-1` 且无 C4477。逐条反查命令/退出码/原始行；宏缺失、串进程或索引对不上均为取证 BLOCK。
  - **[R4-53](11-fx06-r5.md#r4-53) · FX03-R4 运行与宏 PASS，取证 BLOCK**：`W/listing.log:109`、`W:1241` 为 106/106；`W/probe/run.log:1–18` 两配置均 `1944/202002/0x0601`，IOCP、项目后端和 header-only 已定义，禁用宏未定义。压力各 20 次、Release 2+3+5 项与消费者通过。`W/INDEX.txt:185,188` 把两个 X04 汇总都指向 `release-fx01.log:117`，重复项实际在 `:207`。不是实际漏跑。
  - [ ] `FX03-R5` <a id="fx03-r5"></a>**Windows IOCP · 单次运行绑定命令、原始值与共享索引** · 前置：[FB01-R5](README.md#fb01-r5) · 仅新构建、探针、证据与索引目录。
    - **问题与证据**：`W/full-verbose.cmd.log` 无命令头和 rc；`W:381` 端口 59277，`W/full-verbose-full.cmd.log:383` 是另一次的 52524，不能借其 `:1249` 的 rc。`W/INDEX.txt:168–169` 把命令、Start 当结果，`:191` 只有轮数没有 join。两个 G13 合计只索引 16 个完成，实际 32 个。旧脚本不得作为签收工具。
    - **修法**：按[新留档约定](11-fx06-r5.md#capture)在全新 VS 2022 x64 Debug/Release 目录运行。先后验签；沿用 FX03-R4 的真实宏探针和首次编译检查。一次 CTest 调用只用一个运行 ID，同时保存真实参数、cwd、原始输出、rc、摘要；全量重试另起目录。另存两个配置的子构建阶段日志、消费者执行路径和探针编译/执行记录。只用 [FE05-R5](12-evidence.md#fe05-r5) 同一工具生成并回读，不再编辑临时生成器。
    - **验证与预期**：Debug 106 项逐名相等，无漏跑、重复、失败、跳过或超时；I06 五例与真实代理、J07–09 各分支、D10 两个精确数量、两进程 G13 各 16+16、两配置 X04 各自的样本与链接阶段都能回查。Q06/Q08 各 20 次含 join；Release 2+3+5 及两配置消费者符合原卡。检查两个 Release X04 的测试编号、区间和汇总位置确实不同；缺项、错位、假 rc 或回读非零均 BLOCK，禁止手改索引补齐。
  - **[R5-53](13-fx06-r6.md#r5-53) · FX03-R5 Windows 运行 PASS，取证 BLOCK**：`W/Debug/listing.log:109`、`W:1270` 为 106/106；各 20 次压力、两配置宏与消费者、Release 2+3+5 通过。`W/Release/release-fx01.log:129,132,231,234` 的两个进程已区分。回读 1041/1041 仍漏项；`W/idx/INDEX.jsonl:7` 未保留 `W/Debug/Q06-01.log:27` 的完整 trace。退回共享 FE 规则，不退回 IOCP。
  - [ ] `FX03-R6` <a id="fx03-r6"></a>**Windows x64 IOCP · 新候选运行与索引分别交接** · 前置：[FB01-R6](README.md#fb01-r6) · 仅新目录，不改源码、工具或 R5 记录。
    - **问题与证据**：上轮两个 X04 样本将改变；旧索引只记宏进程成功、漏逐项实值，`W/idx/INDEX.jsonl:798,832` 不足以证明配置。旧 106/106 不替代新候选。
    - **修法**：按[运行清单](13-fx06-r6.md#capture)验签，保存双端通用的本机工具单测，VS 2022 x64 两配置首构建、SDK 和目标参数。按 [FX03-R4](#fx03-r4) 同参数编译并执行探针，存源码和七个宏值。采集名单、全量、独立压力、Release 和两套消费者，归档两配置各自的子阶段。用冻结工具 `build`，另开进程 `verify`，保留二者输出、rc 与验签。
    - **验证与预期**：Debug 106/106 按编号和名称一致、无跳过/超时；压力各 20 次有 join 和完整 trace/operation；Release 2+3+5、两配置消费者 ON 3/3、OFF 0 及实际路径正确，无 C4477。逐项抽核 I06、J07–09、D10 两个实值、G13 两版本、Q02 三组、Release 两个 X04 独立汇总和三种 TU 结果。索引全部错误计数为 0；单测、运行、索引各给结论，失败按原因退最小卡。
  - **[R6-53](14-fx06-r7.md#r6-53) · FX03-R6 运行 PASS / 取证 BLOCK**：`W:1270` Debug 106/106；`W/Release/{release,release-fixed,release-fx01}.log:42,67,245` 分别 2/2、3/3、5/5。双配置宏、消费者、首构建及 40 次压力运行已核，未见 C4477。`WI:15,642–648,809–815,1398,1481` 有合键、错分、漏项和阶段缺失；旧 1532/1532 不足以签收。
  - [ ] `FX03-R7` <a id="fx03-r7"></a>**Windows · 只读 R6 原件，另建索引** · 前置：[FE05-R7](12-evidence.md#fe05-r7) 及双端同版新工具清单 · 仅写新交付目录。
    - **问题与证据**：见本卡尾。真实 `W/Debug/full-verbose.stages/duplicate_src/build/duplicate_src.log:2,10` 是非零、LNK2005，旧 `link` 的外层 rc=0 无法替代。
    - **修法**：按[回读约定](14-fx06-r7.md#capture)，`<E>=build/r6-win-evidence`、平台 `win`，新进程分别执行 `build`、`verify`。保留最终工具单测、两条命令及各自 rc、输出和清单。不得改写 `<E>/idx`、原日志、旧工具清单，不重跑 MSVC 或 CTest。
    - **验证与预期**：核 58 份命令记录和原件摘要；两配置各 3 个 TU 键，子 rc 为非零/0/非零，能反查阶段命令和完整行。抽查 Q06 三键、G08 三个子槽、Q02 的 11 个样本及前后序号、FM05 五个自检、消费者两配置。确认六类错误均零、只读验证未改文件，交给 [FX06-R7](#fx06-r7)。
  - **2026-12-21 · FX03-R7 PASS（限 Windows 回读与交付操作）**。`E7/FX03/{build,verify}.out:1–2` 均 1595/1595、六类为 0、rc=0，`E7/FX03/manifests.sha256:5–6` 与交付索引匹配。`W7:1088,1172–1173,1503,1587–1588` 为两配置各 3 个 TU 键。共享判据及 `W7:599,604` 的实值、期望缺口只退 [FE04](12-evidence.md#fe04-r7)、[FE05](12-evidence.md#fe05-r7)，不退 Windows 运行。若回读工具换版，旧 PASS 不转签新索引；仅在另行授权时从相同 R6 原件生成新副本并核对上述记录。

  - **最终产品验收 · 待执行**：由 [FA02](../flash-final.md#fa02) → [FA03](../flash-final.md#fa03) → [FA04](../flash-final.md#fa04) 覆盖 FX03。使用 FA01 新候选，Windows 双配置全量、压力及消费者直接保留本轮原件，不回读 R6。
  - **[首轮 FA02–04 PASS](../flash-final.md#first-review)**：Windows x64 IOCP 两配置各 106/106，压力 20+20，四个负例和双配置消费者已核。FINAL-R2 新 FA01 后重验，按[追补清单](../flash-final.md#repair)逐配置核 8 项实值。FA04 最后一项消费者结束并记录 rc 后才可开始 Linux。
  - **[FINAL-R2 · E 的 FA02–04 实测 PASS](../flash-final.md#r2-review)**：Debug、Release 各 106/106，压力 40/40，消费者及负例通过。FINAL-R3 新 FA01 后按 FA02–04 复验，每配置从 `-V` 核[8 个用例](../flash-final.md#r3-repair)的真实输出。构建失败不得启动名单或测试。FA04 收尾并记下最后一条 rc 后才开始 Linux 传包。
  - **[FINAL-R3 · FA02–04 实测 PASS](../flash-final.md#r3-review)**：Windows 两配置各 106/106，压力 40/40，消费者、负例通过。FINAL-R4 对新包按 FA02–04 完整复验，每配置核 [5 个诊断用例](../flash-final.md#r4-repair)；尤其要同时核 J03 两个来源端点和 `source_changed=1`。记完 FA04 最后一条 rc 后才进入 Linux。
  - **[FINAL-R4 · FA02–04 实测 PASS](../flash-final.md#r4-review)**：F，`E:/tmp/fr4-win-ev/` 两配置各 106/106，诊断 10/10 个位置，压力 40/40，负例通过；消费者 `Debug/4151b159`、`Release/ce6b9280`。`E:/tmp/fr4-ev/RECORD.txt:37–49` 记录本端执行至 21:34:23（UTC+8）。

<a id="fx04"></a>
- [ ] `FX04` **X06：Linux AArch64 原生 epoll 干净复验** · 前置：FH04、FI05、FL05、FJ06、FQ03、FQ04、FQ05、FM03、FM06、FM07、FX02。
  - **问题**：旧 README 的 97/97 没有本轮可核验的 Linux 原始日志，Android 交叉编译也不能代证。
  - **证据**：[BLD03](../../reviews/2026-12-17-flash-review.md#bld03)，原验收指定 AArch64 Linux 上实际执行。
  - **修法**：在用户提供或已授权的原生主机上记录 `uname -m`、`uname -r`、编译器、libc、Asio SHA 和清单。按入口用 `-G Ninja -DCMAKE_BUILD_TYPE=Debug` 全新构建，检查启用 epoll、不是 io_uring 默认后端；跑完整 CTest 和 FX02。对实际消费者用 `readelf -h`、`readelf -Ws` 等核对目标架构与真实 mmsg 引用，保留原始日志。
  - **验证**：核对 P01–04、R01–08、B02 禁用 epoll 的负例、共享 J/C/T/G/Q、FI03 和 FX01 新项。按 FM06/07 各重复 20 次。用独立 Release 目录复跑 T03、Q05 和消费者。确认不是交叉编译只链接或 x64 结果。
  - **预期**：真实 AArch64 两种模式编译、链接和运行成功，列出实际用例及结果。无该主机时写 `NOT-RUN` 并保留 Linux 门禁，不能凭旧报告或其他架构补签。
  - **2026-12-18 · FX06 追补（证据 BLOCK，不等于测试失败）**：独立复核时当前工作区没有可核验的 FX04 原始日志，无法确认上次 Linux 结果对应哪份清单。先向上次执行者索取原始输出或可读取路径；旧日志不能替代本轮共享测试和 R05/R08 修改后的新结果。
    - **前置与工作**：完成共享、Linux 和构建补修，按原卡在已授权的 AArch64 主机执行。交接一份复核者可读的日志索引：①架构、内核、libc、编译器、epoll 宏、Asio SHA、逐文件清单比对；②配置/构建、`ctest -N`、全量、R05/R08 详细观察值和负例符号；③Q06/Q08 各 20 次；④FX02 四目录、两种消费者 ELF 及运行；⑤独立 Release T03、Q05 和消费者。每组保留命令、原始输出和退出码。
    - **预期**：复核者能从同一候选定位上述五组证据。无主机写 `NOT-RUN`；已报告运行但日志不可读时，标为 `BLOCK（缺证据）`，列缺项和应补路径。不能用 NDK 编译、历史通过率或转述的总数代签。
  - **S53 · Linux 运行 PASS，交付证据 BLOCK**：本轮已实际访问 `yukin-kunpeng:~/mmsg_fx06`，上轮“远端日志不可读”不再适用。`build/fx06-env.txt:1–6` 为 AArch64、6.6.0-android、glibc 2.38、GCC 12.3.1；`fx06-listing.txt:108`、`L/full:213` 为 105/105，逐名一致。Q06/Q08 各 20 次进程通过；Release T03/Q05 实际运行。两种消费者 ELF64/AArch64 导入 `sendmmsg/recvmmsg@GLIBC_2.17`，reactive 目标有 epoll 导入。
  - [ ] `FX04-R2` <a id="fx04-r2"></a>**Linux AArch64 · 保留首次全新构建和原生观察** · 前置：[FB01-R2](README.md#fb01-r2) · 仅已授权主机的新目录及日志。
    - **问题与证据**：`build/fx06-build.log:1` 只有 `ninja: no work to do.`，并非首次构建记录；Q06 等缺逐次实值。不能据此断言旧程序没编译，也不能代签新候选。
    - **修法**：同步至独立路径，先逐文件验签并核对 Asio；记录环境、实际 epoll/非默认 io_uring 宏。Ninja 双配置分目录，**第一遍**就保存 verbose 编译及链接；增量构建另命名。按[共用留档步骤](08-fx06-r2.md#capture)取证，另存 R05 五组、R08、J08 的 Linux 路径、实际负例命中行、两种消费者 `readelf -h -Ws` 和运行；交出远端绝对路径与可读索引。
    - **验证与预期**：原生名单与执行集相同，既有注册结构应 105 项，无漏项、跳过、超时。核对 Linux 取消、noop 完整 ec；Release 缓存和实际执行程序来自同目录，两个消费者均为 AArch64 且有两种 mmsg 动态引用。无远端或日志缺失不得放行。
  - **[R2-53](09-fx06-r3.md#r2-53) · FX04-R2 PASS**：`L/build-verbose.log` 已留首次编译及链接命令，`L:1019` 为 105/105；两种消费者均为 AArch64，导入 `sendmmsg/recvmmsg@GLIBC_2.17`，Release 与两组各 20 次压力实值已核对。下一卡是换候选复验，不是退回 Linux 实现。
  - [ ] `FX04-R3` <a id="fx04-r3"></a>**Linux AArch64 epoll · 新候选原生复验** · 前置：[FB01-R3](README.md#fb01-r3) · 仅授权主机独立目录与日志，不覆盖 `~/mmsg_r2`。
    - **问题与证据**：R2 的 G13、FM05、Q06、J08、T09 和 CMake 判定器将改变，`L:528,722–724,819–826,973` 对应旧摘要，不能跨候选签收。
    - **修法**：在 `yukin-kunpeng` 新路径验签，记录架构、内核、libc、工具链和 epoll 宏；按原 FX04、[R3 留档规则](09-fx06-r3.md#capture)用两个全新 Ninja 目录，首次构建即开 verbose。保留 R05/R08、J08、自检与所有共享卡的 `-V`，实际链接诊断、消费者路径和两份 ELF 的 `readelf -h -Ws`。不要要求 Linux 运行 I06 或 Windows Slot-0。
    - **验证与预期**：清单前后一致，原生注册与执行 105 项逐名相等，无失败、跳过和超时；Q06/Q08 各 20 次，Release T03/Q05、双配置消费者和两种 libc 动态引用可复核。交出远端路径、索引及原始行。主机不可用写 `NOT-RUN`，不能复用 R2 PASS。
  - **[R3b](10-fx06-r4.md#r3b) · FX04-R3 运行 PASS，取证退回**：`L/listing.log:108`、`L:1158` 原生 105/105；两组各 20 次压力、Release、消费者与 ELF 均核实。`L:945–953,975–977` 有 R05/R08 实值，缺的是逐场景定位，不是没有运行。
  - [ ] `FX04-R4` <a id="fx04-r4"></a>**Linux AArch64 epoll · 原生复验并核准实际行号** · 前置：[FB01-R4](README.md#fb01-r4) · 仅已授权主机新目录、日志与新回传目录，不覆盖 `~/mmsg_r3b`。
    - **问题与证据**：`L/INDEX.txt:20` 合并多例并漏列 R05/R08；`:12,24` 将 Release X04 汇总指到 `L/release-fx01.log:104–105` 的混合样本。实际自检汇总在 `:108,189`，真实链接在 `:110–112,191–193`。这些坐标只用于说明错误，不能写进新候选索引。
    - **修法**：按原 FX04 与 [R4 取证步骤](10-fx06-r4.md#capture) 验签并保留环境、宏、两套 Ninja 缓存及首次 verbose 构建。按[索引验收](10-fx06-r4.md#index)从 Linux 本次原始文件取行号；区分 CTest 序号、日志物理行号和测试名。单列 R05 的默认/显式 × noop/预投及实际挂起共五组，R08 取消和 abandon 两组，J08 的 Linux 分支。两配置、两个 X04 各自区分样本、汇总、命中行、0/1/2 TU 阶段；消费者分别列四目录、`src.cpp` 拒绝原因、真实运行路径、ELF 和符号。不得复用 Windows 行号。
    - **验证与预期**：原生 AArch64、epoll 启用、非默认 io_uring。清单前后一致，Debug 105 个名称逐一相等，无漏跑、重复、失败、跳过或超时；R05 noop `(asio.system:22,0)`、其余成功 1，R08 取消 `(asio.system:125,0)`、销毁 0 回调且释放。压力各 20 次，Release T03/Q05、五项构建对照、双配置消费者通过，两份 ELF64/AArch64 均有 `sendmmsg/recvmmsg@GLIBC_2.17`（同工具链）。索引逐条回读，全量交付远端路径；若回传，对照两端日志摘要。无主机记 `NOT-RUN`，不可代签。
  - **[R4-53](11-fx06-r5.md#r4-53) · FX04-R4 运行 PASS，取证 BLOCK**：`L/listing.log:108`、`L:1266` 原生 105/105，`L:989–997,1019–1021` R05 五组和 R08 取消、销毁均有实值。40 份回传压力日志摘要与远端一致。`L/INDEX.txt:206,209` 同指 `release-fx01.log:140`，重复项实际 `:253`；`L/INDEX.txt:158,199,203` 引用了命令或 Start。
  - [ ] `FX04-R5` <a id="fx04-r5"></a>**Linux AArch64 epoll · 同一工具验证原生运行及回传证据** · 前置：[FB01-R5](README.md#fb01-r5) · 仅已授权主机和本地新目录，不覆盖 `~/mmsg_r4b`。
    - **问题与证据**：`build/gen_r4_linux_index.py:40–56,193–207,254–267` 先命中即写 PASS，回读只查文本是否在被抄录的那一行，无法拒绝同文不同进程。`L:720–721` 真实两种发送未被收录。`L/macro-probe-compile.log:1` 仅有退出码；同名摘要不能代替命令。
    - **修法**：按[新留档约定](11-fx06-r5.md#capture)同步并前后验签，保留依赖核对、环境、宏命令/输出、Ninja 两配置缓存及首遍 verbose。按原 FX04-R4 跑全量、压力、Release、消费者；保存真实链接阶段记录和 `readelf` 的命令、rc、两种 ELF 及符号，允许 `LC_ALL=C` 固定工具输出语言。回传保留相对路径并比对摘要，用与 Windows 相同版本的 [FE05-R5](12-evidence.md#fe05-r5) 回读。
    - **验证与预期**：Debug 105 项逐名相等、无漏跑/重复/失败/跳过/超时。R05 五组、R08 两组、J08、G13、D10、两个 X04 各自的样本及 0/1/2 TU、压力各 20 次含 join、Release 2+5、双配置消费者及 ELF 均可反查。Linux 不索取 I06 和 Slot-0；J09 公共分支只按实际可观察程度记录。必须交付远端路径、回传校验和与零缺失/重复/错位的回读报告；无主机 `NOT-RUN`，缺证据 BLOCK。
  - **[R5-53](13-fx06-r6.md#r5-53) · FX04-R5 Linux 运行 PASS，取证 BLOCK**：`L/Debug/listing.log:108`、`L:1295` 原生 105/105；40 份压力记录、Release 2+5、两配置消费者通过。`L/Release/release-fx01.log:152,155,277,280` 两个进程未串用。远端另读两份 ELF 确认 AArch64 和两种动态导入，但交付目录缺两次 `elf-*` 的命令/原始输出；`L/idx/INDEX.jsonl:459` 把 `L:992` 驱动自检列为正式操作。1000/1000 不能补证。
  - [ ] `FX04-R6` <a id="fx04-r6"></a>**Linux AArch64 epoll · 原生复验并补两份 ELF 原件** · 前置：[FB01-R6](README.md#fb01-r6) · 仅已授权主机与本地新目录，不覆盖 `~/mmsg_r5`。
    - **问题与证据**：见上。远端临时读产物没有保存本次工具需要的命令和归档；仅回传汇总无法区分自检与实测。
    - **修法**：按[运行清单](13-fx06-r6.md#capture)核对清单及固定依赖，记录原生环境、工具单测、双配置 Ninja 缓存和首构建、Debug 探针。完成全量、独立压力、Release、消费者及两配置子阶段。对 Debug `default-on` 实际产物，分别用 `capture` 的 `elf-header-only`、`elf-separate` 执行 `readelf -h -Ws <对应 artifact>`，保存原始输出、rc 和路径，不拿一个文件做两次。Linux 原件建索引并独立回读，回传保留相对路径和摘要。
    - **验证与预期**：原生 epoll、非默认 io_uring，Debug 105/105 对账、无跳过/超时；R05 自检与 5 组驱动/结果分列、R08 cancel/abandon、J08 公共分支、共享项、压力各 20 次、Release 2+5 及两配置消费者正确。两个文件均 ELF64/AArch64、导入 `sendmmsg/recvmmsg@GLIBC_2.17`（同工具链）。提交远端绝对路径、回传逐文件校验、回读零错误和验签；无主机 `NOT-RUN`，缺证据 BLOCK。
  - **[R6-53](14-fx06-r7.md#r6-53) · FX04-R6 运行 PASS / 取证 BLOCK**：`L:1295` Debug 105/105，`L/Release/{release,release-fx01}.log:42,291` 分别 2/2、5/5，40 次压力及消费者通过。`L/Debug/elf-header-only.log:3,9,22,61,126`、`elf-separate.log:3,9,22,70,165` 已补，ELF64/AArch64、两种 `@GLIBC_2.17` 动态导入正确。`LI:652–658,787–793,825,1345,1428` 仍有共享取证缺口，旧 1479/1479 不足以签收。
  - [ ] `FX04-R7` <a id="fx04-r7"></a>**Linux · 同版回读并补齐原件回传** · 前置：[FE05-R7](12-evidence.md#fe05-r7) 及双端同版新工具清单 · 不依赖 Windows 新索引。
    - **问题与证据**：旧回传 709 份中 707 份逐字节一致。`build/r6-linux-fetched.sha256:702,709` 的 `build.out`、`verify.out` 仅换行差异，原 `.log/.cmd.json` 和索引一致。目录外 `build/r6-fe-unittest-linux.log:218` 本地引用 `UT:1066`，远端为 `UT:1081`，两份不是同一版。不能用本地旧单测替代远端最终版。
    - **修法**：以 `yukin-kunpeng:~/mmsg_r6/build/r6-linux-ev/` 及同级 `r6-fe-unittest-linux.log` 为准，按字节另取副本，保留相对路径和远端清单。另建 R7 工作目录放工具、清单、累计单测和新索引；按[回读约定](14-fx06-r7.md#capture)以 `linux` 读原件，分别运行 `build` 和 `verify`。用二进制安全方式回传，禁止经文本管道改行尾、覆盖旧副本或修改 `~/mmsg_r6`。
    - **验证与预期**：原 709 项和原最终单测分别按远端摘要核对，R7 新交付文件另列核对。复查 56 份命令记录、两份 ELF、两配置共 6 个 TU 键、G08/Q02/FM05、Q06 三键及 Ninja 消费者。六类错误均零，原件与回读前后索引摘要不变。不可访问远端时列缺项，不能重建伪原件；交接后停止。
  - **2026-12-21 · FX04-R7 回读 PASS / 原件回传 BLOCK（暂停）**。
    - **保留**：`E7/FX04/remote-{build,verify}.out:1–2` 均为 1542/1542、六类为 0、rc=0。`L7:1083,1167–1168,1450,1534–1535` 为两配置的 6 个 TU 键。复审时远端原件 709/709，回读前后两份 `linux-originals-*.sha256` 一致。
    - **缺件证据**：原本地 `build/r6-linux-fetched/` 仍为 707/709。对照 `E7/FX04/linux-originals-before.sha256:702,709`，`build.out`、`verify.out` 的预期摘要前缀为 `14d0b180`、`b3882514`，实为 `01d2c4b2`、`a7401476`。`build/r7-linux-delivery/ev/` 同名文件是 **R7** 输出。另缺远端最终版 `r6-fe-unittest-linux.log`；本地旧版第 218 行指向 `UT:1066`，远端是 `UT:1081`。R7 的 67 项单测不能替代 R6 的 30 项。
    - **最小补齐与复核条件**：仅在获准后，从原远端或可验签备份按字节取上述 3 件，另存且保留相对路径；用原清单逐项验齐 709/709，目录外最终单测另核完整摘要和版本。不得覆盖旧副本、手工改行尾凑数或重跑生成替代品。缺原件仍 BLOCK；这部分不依赖 FE 换版。

  - **最终产品验收 · 待执行**：由 [FA05](../flash-final.md#fa05) → [FA06](../flash-final.md#fa06) → [FA07](../flash-final.md#fa07) 覆盖 FX04。新候选必须有原生 AArch64 双配置运行、压力、消费者及 ELF 证据。三份 R6 缺件只影响历史回传结论。
  - **[首轮 FA05–07 PASS](../flash-final.md#first-review)**：Linux AArch64 epoll 两配置各 105/105，压力 20+20，负例、消费者和两份 ELF 导入均已核。与 Windows 重叠的执行偏差见 [FA10-A](../flash-final.md#fa10-a)。FINAL-R2 新包逐配置核 7 项追补实值（无 I07），FA07 收尾后才可开始 Android。
  - **[FINAL-R2 · E 的 FA05–07 实测 PASS](../flash-final.md#r2-review)**：Debug、Release 各 105/105，压力 40/40，消费者、负例及 ELF 通过。旧传输包缺失，摘要和远端输入已核。FINAL-R3 按 FA05–07 复验，每配置核 7 项实值（无 I07），按 [FA10-B](../flash-final.md#fa10-b) 留存新传输包、核验结果和远端原件。FA07 结束并记录后才进入 Android。
  - **[FINAL-R3 · FA05–07 实测 PASS](../flash-final.md#r3-review)**：Linux 两配置各 105/105，压力 40/40，消费者、负例、ELF 通过，原传输包可复核。FINAL-R4 每配置全量中核 J03、G11、C05、G04。按 [FA10-C](../flash-final.md#fa10-c) 分开记录建目录、验包、解包和版本检查，不能用一次 SSH 末条 rc 代替整组。FA07 收尾后才开始 Android。
  - **[FINAL-R4 · FA05–07 实测 PASS](../flash-final.md#r4-review)**：F，`yukin-kunpeng:/root/fr4-final/E/` 两配置各 105/105，诊断 8/8 个位置，压力 40/40，负例、两份 AArch64 ELF 导入通过；消费者 `Debug/3f23e628`、`Release/dddaaf4a`。计数管道和根文件比对方式另记 [FA10-C](../flash-final.md#fa10-c-handoff)。

<a id="fx05"></a>
- [ ] `FX05` **X07：Android arm64-v8a 交叉编译和符号核对** · 前置：FH02、FI05、FL01、FL02、FX02，同一冻结候选。
  - **问题**：原 ELF 只能证明旧版本能链接，不能覆盖接口和 epoll 修复。
  - **证据**：[BLD03](../../reviews/2026-12-17-flash-review.md#bld03)，原基线 NDK r28c 28.2.13676358、API 24、arm64-v8a。
  - **修法**：用官方 NDK 新目录执行下方命令。记录 NDK、目标 triple、API、ABI 和两个链接命令。只构建消费者，不将宿主机运行误作目标机运行。若换 NDK 或 API，单列差异。
  - **验证**：对 `consumer_header_only`、`consumer_separate` 分别执行 NDK 的 `llvm-readelf -h --dyn-syms`，检查 ELF64/AArch64、`sendmmsg`、`recvmmsg` 的 libc 动态引用。动态导入标为 `UND ...@LIBC` 可为正常链接，不等于可执行文件链接失败。另对 FI01 四个短式、FI02 可写代理、FI03 版本宏使用相同 target/sysroot 做只编译检查，可复用 `tests/algorithms.cpp` 和 `tests/batch_layout.cpp`。
  - **预期**：两模式都成功链接且符号和目标正确，原 NDK 编译反例转绿。无设备只记 `compile+link PASS / run NOT-RUN`；不要求为此接入设备。

```sh
cmake -S tests/consumer -B <C-android> -G Ninja -DCMAKE_TOOLCHAIN_FILE=<NDK>/build/cmake/android.toolchain.cmake -DANDROID_ABI=arm64-v8a -DANDROID_PLATFORM=android-24 -DBUILD_TESTING=ON
cmake --build <C-android> --target consumer_header_only consumer_separate --verbose
<NDK>/toolchains/llvm/prebuilt/<host>/bin/llvm-readelf -h --dyn-syms <C-android>/consumer_header_only <C-android>/consumer_separate
```

**2026-12-18 · FX06 追补（仅候选复验，不改生产代码）**：旧 `build/fx05-evidence.txt` 和两份 ELF 已核实为 `compile+link PASS / run NOT-RUN`。G08 补修将改动 FX05 实际编译的 `tests/algorithms.cpp`，重新冻结后按原卡复编默认/版本化配置及代理测试，保留同一清单下的两份消费者链接与符号证据。无设备仍不要求运行，不补签 FX04。

**S53 · Android compile+link PASS / run NOT-RUN**：`build/fx06-android/CMakeCache.txt:18,21,234` 对应 NDK r28c、arm64-v8a、API 24。`build/fx06-android-readelf.txt:5,11,81–82,142,148,243–244` 两种 ELF64/AArch64 都含 `UND recvmmsg@LIBC`、`UND sendmmsg@LIBC`。另核实 `build/fx06-compile-check/` 四份 `.o`，有 G13、D10、C07；版本化目标包含 `asio::v103802_aghlopq`，默认目标无该版本空间。

- [ ] `FX05-R2` <a id="fx05-r2"></a>**Android · 只对新候选复编** · 前置：[FB01-R2](README.md#fb01-r2) · 只建新交叉编译目录及证据。
  - **问题与证据**：本轮改动 `algorithms.cpp`、`batch_layout.cpp`、`connected.cpp`，S53 的目标文件不可跨候选复用。空编译日志不是命令与退出证据。
  - **修法**：按上方 NDK 命令对新清单另建目录，复编两个消费者及四份只编译样本（algorithms 默认/版本化、batch_layout、connected），保留实际命令、退出码、target、sysroot、ABI、API 和两个链接命令。
  - **验证与预期**：新 ELF 和动态符号满足原卡；`llvm-nm -C` 对照 G13、D10、C07 与版本空间，不能只看文件名。无设备仍记 `compile+link PASS / run NOT-RUN`，不把交叉链接当运行。

**[R2-53](09-fx06-r3.md#r2-53) · FX05-R2 compile+link PASS / run NOT-RUN，取证退回**：`N/build-verbose.log:10,12` 及两份 ELF、四份对象已核实。`W/INDEX.txt:40` 只有四个退出值，`N/compile-{algorithms,algorithms_versioned,batch_layout,connected}.log` 均空，无法复查各自命令。空输出不等于没编译。

- [ ] `FX05-R3` <a id="fx05-r3"></a>**Android arm64-v8a · 四份编译命令逐条可复现** · 前置：[FB01-R3](README.md#fb01-r3) · 仅新 NDK 目录、产物及证据。
  - **问题与证据**：上轮缺少四次 `-c` 的实际参数，且 FI01/FI02 将改变全部四份样本的源文件。不能给旧 `.o` 补写推测命令。
  - **修法**：按原 FX05 新建消费者目录，记录 NDK r28c、API 24、arm64-v8a 与实际 clang 路径。复用该构建的 target/sysroot、C++20、宏和 include 参数，分别编 `algorithms` 默认/版本化、`batch_layout`、`connected`。每次启动前把实际执行的命令及 cwd 写入独立记录；运行后立即保存原始退出码、stdout/stderr 和产物路径/摘要。编译器无输出可明确标空，命令和退出码不得为空。保留两次链接、ELF 及符号检查原始命令。
  - **验证与预期**：四次编译分别退出 0，命令能区分版本宏及 4 个不同输出路径；`llvm-nm -C` 核对 `run_g13` 两份、`run_d10`、`run_c07` 和版本命名空间；两份 `llvm-readelf` 均为 ELF64/AArch64 且含两种 `@LIBC` 导入。无设备仍为 `compile+link PASS / run NOT-RUN`；任何命令缺失单列证据 BLOCK。

**[R3b](10-fx06-r4.md#r3b) · FX05-R3 PASS（compile+link）/ run NOT-RUN**：`N/build-verbose.log:12,14` 两份链接；`N/compile-{algorithms,algorithms_versioned,batch_layout,connected}.log:3,7,11` 四条命令、退出 0、摘要与实物匹配。已核对 ELF64/AArch64、两个 `@LIBC` 导入及四个对象中的目标函数、版本空间差异。无设备不要求运行。

- [ ] `FX05-R4` <a id="fx05-r4"></a>**Android arm64-v8a · 随候选复编，不重修已过夹具** · 前置：[FB01-R4](README.md#fb01-r4) · 仅新交叉编译目录与证据。
  - **问题与证据**：FI01-R4A、FI02-R4A 改变 `algorithms.cpp` 与 `batch_layout.cpp`，上面的三个相关对象不能证明新输入。R3b 的取证方法已通过，沿用即可。
  - **修法**：核对同一新清单，在新目录按原 FX05 命令及 [FX05-R3](#fx05-r3) 四条只编译步骤执行；保留两次真实链接、各对象实际 cwd/命令/退出码/摘要和符号工具输出。不得拷贝旧对象、补写执行记录或在宿主机执行目标程序。
  - **验证与预期**：核对 NDK r28c、API 24、arm64-v8a 和目标 sysroot，两个消费者和四个 `.o` 逐个可核验；分别验证两种动态引用，默认/版本化 `run_g13`、`run_d10`、`run_c07` 与版本空间，不锁死符号总数。验签前后一致。无设备 `compile+link PASS / run NOT-RUN`；交接后不得自签 FX06。

**[R4-53](11-fx06-r5.md#r4-53) · FX05-R4 PASS（compile+link）/ run NOT-RUN**：`N/build-verbose.log:12,14,16` 两份链接成功；`N/compile-{algorithms,algorithms_versioned,batch_layout,connected}.log:3,7,11` 命令、退出 0 和实物摘要已核。独立检查两份 ELF64/AArch64 的两种 `@LIBC` 引用，四对象含预期函数，版本空间仅出现在版本化目标。本卡不退修。

- [ ] `FX05-R5` <a id="fx05-r5"></a>**Android · 仅随新候选复编与核对** · 前置：[FB01-R5](README.md#fb01-r5) · 仅新 NDK 目录、对象和证据。
  - **问题与证据**：`FI02-R5A` 会改 `tests/batch_layout.cpp`，`N/compile-batch_layout.log:11` 是旧对象，不能代表本轮。共享 FE 工具只服务宿主平台，不能成为 Android 或消费者依赖。
  - **修法**：同一新候选按原 FX05 命令、[四份编译留档](#fx05-r3)重新构建。保存前后验签、NDK 版本、target/sysroot、两条链接、四条只编译及 `llvm-readelf`、`llvm-nm` 的命令、cwd、rc、原始输出和产物 SHA。保留独立 Android 索引，不接入 CTest 解析。
  - **验证与预期**：NDK r28c、arm64-v8a、API 24；两份 ELF64/AArch64 均有 `sendmmsg/recvmmsg@LIBC`，四份对象可核实 `run_g13` 两配置、`run_d10`、`run_c07` 和版本空间区别。无设备 `compile+link PASS / run NOT-RUN`，不以宿主执行代替。三端交接齐后修复者停止。

**[R5-53](13-fx06-r6.md#r5-53) · FX05-R5 PASS（compile+link）/ run NOT-RUN**：`N/build-verbose.log:12,14,16`、`N/readelf.txt:13,83–84,150,245–246`、`N/compile-{algorithms,algorithms_versioned,batch_layout,connected}.log:3,7,11`。独立核对两份 ELF、四个对象的摘要和符号，版本化差异正确。无设备，未运行。此卡不退修。

- [ ] `FX05-R6` <a id="fx05-r6"></a>**Android arm64-v8a · 只按新候选复编** · 前置：[FB01-R6](README.md#fb01-r6) · 仅新 NDK 目录和证据。
  - **问题与证据**：R6 两个 X04 文本不改变 Android 实现；但 `tests/CMakeLists.txt` 属受测清单，原 [换候选规则](11-fx06-r5.md#capture) 要求三端同一身份，不能把 R5 产物改名。
  - **修法**：按原 FX05、[FX05-R3](#fx05-r3) 的命令和留档方式，在新目录用 NDK r28c、API 24、arm64-v8a 重新链接两个消费者、编译四个对象。保存实际参数、cwd、rc、输出、前后验签与产物摘要。无需运行宿主 FE 工具。
  - **验证与预期**：两份 `llvm-readelf` 均为 ELF64/AArch64 且有两种 `@LIBC` 引用；`llvm-nm -C` 核 `run_g13` 默认及版本化、`run_d10`、`run_c07`，仅版本化对象有对应版本空间。无设备 `compile+link PASS / run NOT-RUN`。三端交接后 Flash 停止。
  - **[R6-53](14-fx06-r7.md#r6-53) · FX05-R6 compile+link PASS / run NOT-RUN**：`N/build-verbose.log:12,14,16`、`N/readelf.txt:7,13,83–84,144,150,245–246,353`，NDK r28c、API 24、arm64-v8a，两份消费者和四个对象均已核摘要和符号。无设备；R7 仅回读工具变更，不派 Android 复编卡。新构建任务 [CM09](../flash-build.md#cm09) 是另一份交付。

  - **最终产品验收 · 待执行**：[FA08](../flash-final.md#fa08) → [FA09](../flash-final.md#fa09) 覆盖 FX05。新候选重建两份消费者和四个对象，核符号；无设备时运行单列 NOT-RUN。
  - **[首轮 FA08–09 compile+link PASS / run NOT-RUN](../flash-final.md#first-review)**：两份消费者链接、四对象实例化、符号与摘要已核。FINAL-R2 的 `algorithms.cpp`、`connected.cpp` 将变化，按新包重做 FA08–09，逐条记录 `llvm-readelf`、四次 `llvm-nm` 及摘要命令与 rc。不得在宿主运行。
  - **[FINAL-R2 · E 的 FA08–09 编译链接 PASS](../flash-final.md#r2-review)**：两份消费者、四份对象、符号和摘要已核；Android 16 两个真机消费者通过，另七项功能用例 NOT-RUN。FINAL-R3 按 FA08–09 仅验新包的编译链接和产物，未另授权不操作设备。配置命令不省略，四次 `llvm-nm` 和四次对象摘要各留单独 rc 与原件，不能合并。
  - **[FINAL-R3 · FA08–09 编译链接 PASS / run NOT-RUN](../flash-final.md#r3-review)**：两份消费者、四对象及全部摘要一致。FINAL-R4 的 `algorithms.cpp`、`connected.cpp` 有诊断变更，按新包重做 FA08–09；保留完整参数及逐对象记录。不得在宿主运行或自行派发设备测试。
  - **[FINAL-R4 · FA08–09 编译链接 PASS / run NOT-RUN](../flash-final.md#r4-review)**：F，`E:/tmp/fr4-android-ev/` 两份消费者、四对象、符号与摘要通过。`E:/tmp/fr4-ev/RECORD.txt:88–95` 八条命令各自 rc=0。无设备执行成绩，不转签旧结果。

<a id="fx06"></a>
- [ ] `FX06` **独立只读复审：检查测试真能拒绝错误** · 前置：FX03、FX04、FX05 · 执行者：用户或另开独立复核会话；修复者只交接。
  - **问题**：测试名、注释和执行成功不足以证明目标动作发生、错误可见。
  - **证据**：[DOC01](../../reviews/2026-12-17-flash-review.md#doc01)，原主计划 §5 要求新增或实改测试独立复审；本轮 VFY01–18 有多项“原测试绿但动作不存在”。
  - **修法**：提供冻结候选、原合同、测试名、命令和原始结果给独立复核者，不要求其采信修复者结论。逐个核实从 `main` 到生产函数、前置触发、断言、失败退出和对照；审查人不改候选，不启动子代理。任何未通过项回到最小对应卡，不做整组重写。
  - **验证**：至少回答下列错误会被哪条断言发现：混淆 bytes/条数、只读首包、丢第 65 段、忽略代理转换、短重载吞条件、默认立即重入、提前释放 work、销毁仍提交、IOCP 用用户地址、旧操作读新 socket、首轮固定 continuation、漏过滤 total、按 offered 前移、强制额外分配、等长错序、绕过 immediate、缺少或重复实现 TU。核对原 B–X 未改动卡仍适用的验收证据。实际变异、判定器自检、静态推演分开；只读复核者不在原树执行变异。
  - **预期**：每项有明确观察点、可核实证据和复核结论。缺任何必测平台、反例不具区分力、发现新问题或没有独立复核者，均留 BLOCK 并列卡号。修复后重跑受影响用例和平台，再独立复审。
  - **2026-12-18 · FX06 追补（本次独立复审结论：BLOCK，FX07 未放行）**：旧清单 `build/fx03-candidate-sha256.txt` 共 52 项匹配，清单文件 SHA-256 为 `a480159d282a9cf541ea6e3ee5ced68417983331f73d692f0ed97457b18e2c3a`。原 7 项生产修复未发现需要回退的依据；本次退回测试与证据。P1-01～05 依次对应 FH04、FJ06、FL02、FL04、FM05，编号仅属于本次复审。其余范围见[追补派发清单](README.md#fx06-followup)。
    - **再次交接**：修复者按卡列出新增观察点、能拒绝的坏样本、实际退出结果、仍未运行项，并提供新清单和 FX03–05 原始日志索引；到此停止。独立复核者重新核对上述 17 类反例，特别检查 G08 返回值、Q05 两个位置样本、T11 释放时序、J08 早退、排空线程 ready 先后及实现 TU 0/1/2 对照。缺平台、样本不可区分或修复者自签均不通过。
  - **2026-12-18 · 第二次独立复审：[S53](08-fx06-r2.md#s53) 为 FX06 BLOCK**。53 项匹配不等于测试充分。17 类反例中 11 类核心区分能力有依据，4 类缺运行实值，2 类判据不完整；另有 I06 绕过代理、T11 借用寿命、Slot-0 释放观测、FM05 格式串等专项缺陷。逐项证据和保留的 PASS 见[复核索引](08-fx06-r2.md#counterexamples)。原卡的历史结论保留，FX07 未授权。
  - [ ] `FX06-R2` <a id="fx06-r2"></a>**修完后的下一次独立只读复审** · 前置：FX03-R2、FX04-R2、FX05-R2 对应同一新摘要 · 仅用户或独立复核者。
    - **问题与证据**：S53 中 `W/I06:16` 文案称代理转发，实际却调 `raw`；`L/FM05:16` 打印负数仍通过。仅看成功标签、预期文案或旧 PASS 都不可靠。
    - **复核方法**：先重验两端清单和依赖，再从注册、main、发起、实际接收调用的对象、状态采样追至失败退出。对照全部 R2 子卡和 17 类反例，重点检查代理接收者、销毁顺序、两轮同 socket、timer 失败方、线程清理、原始事件/目标 JSON/链接符号自检。把实际运行值、判定器自检、静态推演和未运行项分列；不改源码或原始日志，不在原树变异，不派子代理。
    - **验证与预期**：每条给出候选、平台、源码与原始日志行号、PASS/BLOCK；缺实值退回最小取证卡，判据错误退回对应子卡。全部满足才可独立给出 `FX06 PASS`。修复者只能交接，不能勾本卡；即使 PASS，记录 FX07 仍须用户另行明确授权。
  - **2026-12-18 · 第三次独立复审：[R2-53](09-fx06-r3.md#r2-53) 为 FX06-R2 BLOCK**。38 张中 22 张保留 PASS、13 张定点追补、FX03/FX05 两张补证、本卡 BLOCK。17 类反例的运行、自检和静态风险见[逐项索引](09-fx06-r3.md#counterexamples)。不是新候选签收，FX07 未授权。
  - [ ] `FX06-R3` <a id="fx06-r3"></a>**独立只读复审 · 仅复核者执行** · 前置：[FX03-R3](#fx03-r3)、[FX04-R3](#fx04-r3)、[FX05-R3](#fx05-r3) 同一新清单，原始证据可读。
    - **问题与证据**：上轮 `W:117,405` 及 `W:975–988` 表明即使全量测试成功，诊断也可能错误、自检可能多计；FM05 超时分支的同步与 FX01 符号归属需静态复核，不能以压力次数代替。
    - **复核方法**：先独立验候选、Asio、差异与双端注册/执行名单。逐张从入口追到生产调用、观察、正式判定、坏样本和非零出口，尤其核实变参类型/索引范围、ready 超时后读取顺序、I06 首次完成后排空、单一错误步长样本、未执行操作标记、符号实体与 `src.cpp` 的 1/0。对照新日志复查保留项及 17 类反例，逐条给源码和原始日志位置；分列实际运行、判定器自检、静态推演、变异和未运行。Android 无设备不要求运行。
    - **验证与预期**：只读，不改候选、不回填证据、不派子代理、不在原树变异。缺证据退相应平台卡，断言不成立退最小修复卡。只有全部满足才给 `FX06 PASS`，否则 `FX06 BLOCK` 并列缺项。Flash 交接即停，不能自签；通过后仍须用户另行明确授权才可进入 FX07。
  - **2026-12-18 · 第四次独立复审：[R3b](10-fx06-r4.md#r3b) 为 FX06-R3 BLOCK**。17 张工作卡中 [11 PASS、6 张局部退回](10-fx06-r4.md#results)，本卡独立计数。原合同 [16/17 类反例](10-fx06-r4.md#counterexamples) 具备核心区分力；第 17 类仍可能误收无关符号。未发现需修改生产实现的依据，FX07 未授权。
  - [ ] `FX06-R4` <a id="fx06-r4"></a>**独立只读复审 · 仅用户或独立复核者** · 前置：[FX03-R4](#fx03-r4)、[FX04-R4](#fx04-r4)、[FX05-R4](#fx05-r4) 同一新候选、证据可读。修复者到此停止。
    - **问题与证据**：`W:1067` 的 44/44 未覆盖模板末词；`W:974` 的 4/4 不能排除因超限误拒；`L/INDEX.txt:24` 并未引用真实汇总。只核成功行或转述仍可能误签。
    - **复核方法**：独立核验清单、差异、Asio、双端名单与实际运行。逐卡从注册或脚本入口追到正式调用、观察、断言及失败退出。重点复核完整字段与混合诊断、I06 逐次预算及拒绝原因、D10 两处访问前的范围检查、两个 G13 进程各 16 条真实预投。核对宏探针参数、原始日志区间、命令与退出码，抽查错行/串进程；复核保留项及全部 17 类反例，不能沿用 R3b 日志签收 R4。
    - **验证与预期**：按[本轮清单](10-fx06-r4.md#dispatch)列 8 张工作卡及 17 类反例，逐项给源码、原始日志行号与 PASS/BLOCK，分列实际运行、自检、静态推演、实际变异及未运行。只读、不改候选和证据、不派子代理、不在原树变异。缺项退最小子卡，完整满足才可判 `FX06 PASS`；否则 `FX06 BLOCK`。即使 PASS，FX07 仍需用户另行明确授权。
  - **2026-12-18 · 第五次独立复审：[R4-53](11-fx06-r5.md#r4-53) 为 FX06-R4 BLOCK**。8 张工作卡 [4 PASS、2 张局部修复、2 张取证退回](11-fx06-r5.md#results)。[17 类反例](11-fx06-r5.md#counterexamples) 中 16 类核心区分力通过，剩第 17 类 MSVC 分类。新增 FE 组拆解两个平台共有的取证缺口，不是生产问题；FX07 未授权。
  - [ ] `FX06-R5` <a id="fx06-r5"></a>**仅独立复核者 · 原始证据与取证工具分开审查** · 前置：[FX03-R5](#fx03-r5)、[FX04-R5](#fx04-r5)、[FX05-R5](#fx05-r5) 对应同一新候选，双端同一工具摘要、原始记录可读。Flash 不执行。
    - **问题与证据**：R4 两端 X04 重复项均引用了缺失进程的 70/70，汇总文本正确也能串进程。D10 两个成功值相同不能证明多一项会被拒绝；真实 MSVC 正例也不能排除路径串码。
    - **复核方法**：独立验清单、依赖、差异和工具摘要；逐卡追入口、正式判据、自检与非零出口。核对中英文诊断码与字段来自同一位置、普通/空组二者都先验数量；抽查 FE 是否以独立预期集合检查缺失、重复、错位、错值与真实 rc。直接读两端原始记录，分别核 Release 两个 X04、每个 G13 的 16+16、压力 join 与结果、消费者实际路径和平台专项。对照 Android ELF、四个对象和未运行项，不能只读工具的 PASS。
    - **验证与预期**：按[R5 清单](11-fx06-r5.md#dispatch)对 11 张工作卡和全部 17 类反例分别列源码、原始行、实值及 PASS/BLOCK。运行、自检、静态推演、实际变异与未跑项分列。只读、不回写、不派子代理、不在原树变异。工具错退最小 FE 卡，原始记录缺失退相应平台卡，测试判据错退 A 组对应卡。全部满足才能给 `FX06 PASS`，否则 `FX06 BLOCK`；FX07 仍须另获用户明确授权。
  - **2026-12-18 · 第六次独立复审：[R5-53](13-fx06-r6.md#r5-53) 为 FX06-R5 BLOCK**。11 张工作卡：[3 PASS、6 张局部退修、2 张运行通过但取证退回](13-fx06-r6.md#results)。[17 类反例](13-fx06-r6.md#counterexamples)中 16 类完整通过；第 17 类真实对照通过，仅两个样本输入退修。未发现新增生产缺陷。实际复核、原始运行、自检及静态推演分列于派发单。未授权 FX07。
  - [ ] `FX06-R6` <a id="fx06-r6"></a>**独立只读终审 · 修复者不得执行** · 前置：[FX03-R6](#fx03-r6)、[FX04-R6](#fx04-r6)、[FX05-R6](#fx05-r6) 完整交接，同一候选、双端同版回读工具、原件可访问。
    - **问题与证据**：R5 工具均报告 `VERIFY OK`，仍能见到被截断的 trace、缺失的 ELF 记录及错分的自检；两条 `result=match` 也没有构造指定反例。必须从原始输入独立判断。
    - **复核方法**：先验清单、依赖、差异和工具版本，逐卡从入口追到判定及失败退出。直接核实 80 键中这两个输入、真实子链接及对应阶段摘要；抽核命令/rc、同文异进程、实际与期望分界、Q06 跨行、Q08 正式值、补齐的 FE04 键及完整 JSON 回读。核对双端原始名单、压力、Release、宏、消费者、Linux ELF 和 Android 产物。不拿 Python 统计替代原测试。
    - **验证与预期**：按[R6 派发单](13-fx06-r6.md#dispatch)列 10 张工作卡和 17 类反例，各给源码、原始文件与物理行、实值、PASS/BLOCK 和最小退回卡；实际运行、自检、静态推演、实际变异和未跑项分列。不得改候选或原件、派子代理或在原树做变异。未满足则 `FX06 BLOCK`，全部满足才可 `FX06 PASS`。FX07 仍需用户另行明确授权。
  - **2026-12-20 归档 · [FX06-R6 BLOCK](14-fx06-r7.md#results)**。10 张工作卡中 3 张 PASS、5 张 FE 局部 BLOCK、2 张运行 PASS / 取证 BLOCK。[17 类反例](14-fx06-r7.md#counterexamples)全部通过；缺陷在取证工具和回传，未发现新增生产缺陷。`verify` 旧计数不能证明未声明的键存在。FX07 未放行。
  - [ ] `FX06-R7` <a id="fx06-r7"></a>**独立只读复审 · 仅取证差异** · 前置：[FX03-R7](#fx03-r7)、[FX04-R7](#fx04-r7) 同一 R6 受测候选及原件、同版新工具、双端交付可读；修复者不得自签。
    - **问题与证据**：原自检 `UT:1067–1090` 未实际篡改后调用 `verify_index`；`WI:1398 LI:1345` 无子阶段信息。仅凭新的总行数增长或单测全绿仍不能判通过。
    - **复核方法**：先核 R6 受测身份、采集及两次回读履历，不得把 CM 候选或其日志混入。沿 [R7 顺序](14-fx06-r7.md#dispatch)逐卡检查正式入口和失败出口、有效小样本及单字段错误的自检原件；复查双端原始记录和新索引，抽核 TU 阶段完整诊断、同文异块、同行三键、Q02 跨行、消费者及回传差异。复核者只读，可独立运行 `verify`，不改原件或索引，不在原树变异，不派子代理。
    - **验证与预期**：列 7 张工作卡的 PASS/BLOCK、原件和新索引位置、实值及最小退回卡。分清沿用的 R6 运行、工具自检、本次只读操作、静态推演与未运行项。仅身份不变、原 17 类结论仍成立且所有取证缺口关闭时方可给 `FX06 PASS`；否则 `FX06 BLOCK`。不签 CM 构建变更，FX07 仍须用户另行授权。
  - **2026-12-21 独立复审 · FX06-R7 BLOCK**。沿用 [R6 的 17 类产品结论](14-fx06-r7.md#counterexamples)。取证工具仍有期望值、诊断来源和自检覆盖缺口，Linux 回传未齐。索引 `VERIFY OK` 不代表产品验收通过，取证缺口也不算 CTest 失败。**暂停 FE 返工**，保留工具、原件和索引；[FD 整理](15-discipline.md#dispatch)只处理工程纪律，不消除上述缺口，不授权 FX07。
    - **最小退回范围**：[FE01 选集](12-evidence.md#fe01-r7)、[FE02 诊断来源](12-evidence.md#fe02-r7)、[FE03 重复样本键](12-evidence.md#fe03-r7)、[FE04 原因与行段](12-evidence.md#fe04-r7)、[FE05 期望与回读自检](12-evidence.md#fe05-r7)、[FX04 回传三件](#fx04-r7)。[FX03](#fx03-r7) 的回读操作保留通过。共 6 张有缺口，本卡是独立复审，不重复计作第 7 张工作卡缺陷。
    - **复核门槛**：如获授权恢复，按[同版依赖与证据边界](14-fx06-r7.md#r7-evidence)核对各卡的有效对照、原始行段和三件回传；区分静态推演与实际执行。工具换版须看双端同版新索引，不以旧键数或单测数代签。未全部满足前维持 BLOCK，不自动派发下一轮。

  - **新候选 · [FX06-FINAL](../flash-final.md#fx06-final) 独立复审待执行**：前置 [FA10](../flash-final.md#fa10) 完整交接。按本轮产品实测、证据及 17 类断言判定。R7 工具和回传问题留在旧卡，不要求修复 FE、生成索引或让旧复审转绿。仅独立复核者可判 `FX06-FINAL PASS/BLOCK`。
  - **[首轮 FX06-FINAL BLOCK](../flash-final.md#first-review)**：FA01–09 和 17 类反例 PASS；FA10 缺部分命令与 rc，平台顺序偏离合同；原功能用例另退 J03/I07、C05、G04、G05/G11、J02/J04 五组。未发现新的生产缺陷。Flash 按[派发单](../flash-final.md#dispatch-r2)交接新 FA10 即停；仅由独立复核者执行 [FX06-FINAL-R2](../flash-final.md#fx06-final-r2)。FX07 仍未授权。
  - **[FINAL-R2 · FX06-FINAL BLOCK](../flash-final.md#r2-review)**：17/17 类 PASS，6 张功能 PASS；仅退 C05 发送端回写、J02 尾槽区分性、8 项实值诊断和 FA10 记录与失败停止纪律。未发现新生产缺陷。Flash 按[本轮派发单](../flash-final.md#dispatch-r3)交接即停。[FX06-FINAL-R3](../flash-final.md#fx06-final-r3) 只由独立复核者执行；旧结果不转签，FX07 仍未授权。
  - **[FINAL-R3 · FX06-FINAL BLOCK](../flash-final.md#r3-review)**：17/17 类、8/8 张功能断言通过。只退 J03 字段、G11 计数、四处字节显示及 FA10 执行记录。Flash 按 [FINAL-R4](../flash-final.md#dispatch-r4) 完成 [FA10 收尾](../flash-final.md#r4-compare)即停。仅独立复核者执行 [FX06-FINAL-R4](../flash-final.md#fx06-final-r4)；FX07 未授权。
  - **[FINAL-R4 初判 · FX06-FINAL BLOCK](../flash-final.md#r4-review)**：候选 F 诊断 5/5、17 类反例均 PASS。逐字节显示允许逗号，不退测试。仅退 [FA10-C 四项执行偏差](../flash-final.md#fa10-c-handoff)，保留同次证据，不发起下一轮。
  - **[FINAL-R4 终判 · FX06-FINAL PASS](../flash-final.md#r4-decision)**：2026-12-22 用户接受仅限 F 的四项一次性例外。独立复核者确认两端原包摘要一致，依据原件作出终判。未重跑，Android 运行 NOT-RUN。

<a id="fx07"></a>
- [x] `FX07` **X09：对齐历史、当前状态和可复查交付记录** · 前置：FX06 通过且取得记录授权 · 文件：根 `README.md`、`docs/plans/udp-mmsg-extension-plan.md`、`docs/plans/execution/README.md` 和获准的相应卡下证据。
  - **问题**：实现、历史 M0 快照、当前验收状态和候选没有对齐。
  - **证据**：[DOC01](../../reviews/2026-12-17-flash-review.md#doc01)，根状态与原计划的时间截面不同，原任务勾选需要授权。
  - **修法**：保留 M0 和首次审查历史，新增带日期的当前状态、同一候选标识及证据索引。分别记录工具链、SDK/内核/libc、命令、实际测试名与数目、失败或未执行、消费者构建模式和独立复核结果。明确模板实际布局差异及是否接受；无授权不搬动生产文件、不批量勾旧卡。若尚未通过，只按入口模板交接阻塞，不发布通过声明。
  - **验证**：从 README 链接可追到执行入口、具体审查编号、修复卡、平台和复审证据；检查链接、卡号和候选一致性。旧日志、重复目标、OFF 配置、Android 未运行不可计入新运行数。
  - **预期**：读者能分别判断实现范围、已验证平台、未跑项和剩余风险。只关闭获授权且证据完备的阶段，不声称业务吞吐收益或未测系统已通过。
  - **2026-12-21 · 最终记录仍未授权**：新候选的 FX06 前置特指 `FX06-FINAL PASS`，不是历史取证工具验收。还须用户另行明确授权记录。以本轮原件路径为准，不新增 Python 索引要求。
  - **2026-12-22 · 已授权并记录**：用户明确授权执行 FX07。记录写入根 `README.md`（“Current acceptance record (2026-12-22)”）、[主计划当前状态](../udp-mmsg-extension-plan.md#current-status-2026-12-22)、本页和 [flash-final.md](../flash-final.md#fx07)。仅文档收尾：未改代码、未重建、未补跑、未重冻、未提交或发布。候选 F `195560263cedde8e92237cdb347f58a5be864a49a0418415c92622a78c83b29b`，FX06-FINAL PASS 为独立复核者终判；FA10-C 四项一次性例外与 Android 运行 NOT-RUN 保留，历史 BLOCK 不重写。
