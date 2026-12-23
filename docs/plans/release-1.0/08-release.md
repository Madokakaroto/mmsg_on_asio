# G08 · 同一候选的验收、独立复审与发布

[主计划与授权边界](../release-1.0.md#policy) · [命令约定](../release-1.0.md#commands)。RC01 准备内容，RC02–06 是五张独立验证卡，RC07 独立复审；RC08–10 不是 Flash 自动续做项。**默认修复者最远停在 RC06**。任何 `NOT-RUN` 不能转签为通过。

<a id="rc01"></a>
### [ ] RC01 · 候选版本和一次性验收范围

- **前置 / 证据**：G01–07 的交付已齐，只有明确列给本组的实机/跨平台复验可待跑；PUB01、Android 支持等级、发布范围已由用户确认。不是所有 P2 都必须实施，按[审查索引](../release-1.0.md#coverage)核对延期项。先看 `git status --short`、`git diff --check`、子模块及新增文件，不触碰用户未交付改动。
- **改动**：仅将 `project()`、`include/mmsg/version.hpp`、用户文档的版本示例和 `CHANGELOG.md` 对齐 `1.0.0`（宏 100000），无需预先声称已发布。测试应请求 `find_package(mmsg_on_asio 1.0 CONFIG REQUIRED)`；保留不兼容主版本负例。冻结前确认包模板、示例、许可和所有未跟踪的新文件都包含在候选内。不创建标签。
- **候选识别**：用实际 Git 提交，或 HEAD + 清楚的本轮工作树差异/新增清单识别候选。同机只读原树，多机必须用用户授权的同一快照，不混旧构建或只传 HEAD 漏掉新文件。必要时用原生 `cmake -E tar` 从仓库根按本次交付清单打一个输入包到 `build/`、`cmake -E sha256sum` 对比同一包；仅带受测源、构建、必要文档和固定依赖，禁带 `.git`、构建产物、个人环境数据。无传输授权就由用户提供验证环境。不制作 FE 索引或永久快照库。
- **预期 / 复测规则**：交接候选标识、配置范围和待跑项。验证中不修代码；首个非预期失败保留命令、诊断和未跑项，退最小卡。受测源码、测试、依赖、构建或版本变化须重新确定候选、重跑受影响的正式门禁；跨后端共享输入变化重跑所有相关平台，不能拼接不同输入的通过结果。只有纯文案差异才可由独立复核者确认只重验文档/包装。

<a id="native"></a>
## RC02–04 共用原生验收配方

每一格都在同版本、同输入的干净源码工作区，从空构建树开始。每个编译器独立，禁止在同一 CMake 缓存切换编译器。选一条配置命令；实际运行时把 `<compiler>` 换为 `g++` 或 `clang++`，不要照抄占位符。

```sh
cmake --preset debug -G "Visual Studio 17 2022" -A x64 -DMMSG_STRICT_WARNINGS=ON -DMMSG_INSTALL=ON -DMMSG_BUILD_EXAMPLES=ON -DMMSG_BUILD_BENCHMARKS=OFF
cmake --preset debug -G Ninja -DCMAKE_CXX_COMPILER=<compiler> -DMMSG_STRICT_WARNINGS=ON -DMMSG_INSTALL=ON -DMMSG_BUILD_EXAMPLES=ON -DMMSG_BUILD_BENCHMARKS=OFF
```

```sh
cmake --build --preset debug --verbose
ctest --preset debug -N
ctest --preset debug
ctest --preset debug -R "^mmsg[.](mode|track|flags|port|example)[.]" -V
ctest --preset debug -L "^negative$" -V
cmake --build --preset debug --target mmsg_check_consumers
ctest --preset stress --repeat until-fail:20
```

每个编译器再将配置、构建、测试和矩阵中的 `debug` 换 `release` 跑一次；最后一行压力只在 Debug 运行。输出按需使用 CTest 原生 `--output-log` / `--output-junit` 存在相应 `build/` 内。`-V` 抽查不是额外覆盖。为减少重复，若已用全量 `-V` 并核实实值，可省两条 `-V` 分组复跑。

- **名单核算**：原 Windows 106 / Linux 105；新增 flags 3、modes 六格 + split/oom/rollback 共 9、版本负例 2、追踪 3、Windows 头序 1、显式开启的示例 3。按本计划应为 Windows **127** / Linux **125**；默认关示例时为 **124 / 122**。独立子项目矩阵、压力重复、可选基准不混计。实际卡片若新增了独立测试，逐名解释差额；不能只改总数或靠重复注册补齐旧用例。
- **原生通过条件**：Debug/Release 全量实跑，失败、禁用、跳过、超时均 0。核 `G13.versioned`、六种模式、三种追踪、T11、Q02、J07/J09。六个负例的失败阶段和诊断正确，矩阵含旧四组和安装后消费，ON 实跑、OFF 零注册。每格 Debug 压力 Q06、Q08 各 20 次停止于首错，不能只看末次输出。临时目录、自检输出行数、端口和日志格式不得成为新的发布条件。

<a id="rc02"></a>
### [ ] RC02 · Windows x64 / MSVC / IOCP

- **前置 / 证据**：RC01。只有 Windows 能证明真实 DLL 导入、Windows 头先包含、Slot-0 和取消代理工作。
- **验证**：按[原生配方](#native)选 VS 2022 x64，核 SDK、工具集、目标版本、编译选项、Debug/Release 实际产物。抽查 `I06, I07, J07, J09, port.win_headers`；对 D 两格执行 CFG08 导入/导出检查，核 noeh 的真实编译配置。
- **预期**：两配置均达到原生条件，IOCP 未退化为 select，待决 Slot-0 只交付首项、销毁无用户调用；模块来自本配置。首错退 CFG、PORT 或具体消费卡，原产品失败独立报出，不修改测试迁就。

<a id="rc03"></a>
### [ ] RC03 · Linux x86_64 / epoll

- **前置 / 证据**：RC01。历史 AArch64 结果不能代替 x86_64；记录 `uname -m`、编译器及 libc。
- **验证**：GCC、Clang 各自按[原生配方](#native)测两配置。核真实编译器与消费者子构建一致，`P01–P04, R05, R08`、CFG02 分离对象与 CFG08 的 `NEEDED` 和符号。确认 `ASIO_HAS_EPOLL` 生效，未启用 `ASIO_HAS_IO_URING_AS_DEFAULT`。
- **预期**：两编译器分别有完整结果；未装 Clang 等记对应格 `NOT-RUN`，不能用 GCC 重复跑替代。不宣称未运行的 musl 平台通过。

<a id="rc04"></a>
### [ ] RC04 · Linux AArch64 / epoll

- **前置 / 证据**：RC01。须在获准的 AArch64 原生环境实跑；不能从交叉链接或 Android 推断。
- **验证**：同 RC03，GCC、Clang 分开，核 `uname -m` 与 `readelf -h` 为 AArch64，动态消费者和真实回环都运行。用 `readelf --dyn-syms --wide` 检查实际引用批量函数的动态产物；符号版本随 libc，不硬编码历史版本号。
- **预期**：每格满足原生条件。缺环境不擅自连接历史主机；如用户决定缩小工具链承诺，须在 RC01 明确重定范围并对齐说明，不允许修复者自行豁免。

<a id="rc05"></a>
### [ ] RC05 · Android arm64-v8a / API 24

- **前置 / 证据**：RC01、[LAB06](07-validation.md#lab06)。按已确认的 Tier-2 基线验收。开发树在 Android 14 / API 34 容器里实跑 35 项均通过，运行结果单独留档。
- **验证**：用 RC 专用空目录执行 LAB06 两套配置、消费者实际链接、四个模板目标和符号检查。核 NDK、Clang、ABI、API 及 `ASIO_SEPARATE_COMPILATION` 的分离消费者。
- **预期**：两消费者 compile+link 成功，四个目标覆盖预期实例化，`run NOT-RUN` 单独写明。未运行不计入原生用例数。缺 NDK 或链接失败阻断本项。

<a id="rc06"></a>
### [ ] RC06 · 插桩回归与可解释的性能基线

- **前置 / 证据**：RC01、LAB01–05。使用同一输入，Sanitizer 与性能运行绝不共享编译参数。
- **验证**：Linux x86_64 按 LAB02 两预设分别构建并无过滤执行 `ctest --preset asan-ubsan` 和 `ctest --preset tsan`。检查插桩、有效名单及诊断；另用干净的 Windows、Linux Release 非插桩树按 LAB03–05 启用 benchmark，构建后 `ctest --preset release -L "^benchmark$" -V`。核对适用路径、完成量和样本；只比同机同负载。
- **预期**：两种插桩全量无报告；若运行库确实不可用，须用户在复审前明确是否调整门槛，不能把未测记作成功。性能样本正确、方法可复现即可，不对倍率设门槛。报告各格实际命令/结果、首错或缺项后，**Flash 停止并交接 RC07**。

<a id="rc07"></a>
### [ ] RC07 · 独立只读复审（非修复者）

- **前置 / 证据**：RC02–06 均已按批准范围交接。由用户指定的独立复核者完成，不让修复者自签，不自动派子代理。读本轮实际输入、源代码、测试、CMake 目标、执行输出；旧版记录只供参考。
- **验证**：逐项核对[13 项映射](../release-1.0.md#coverage)及新增风险。至少追到：高位 flags 在窄化前被拒且无 I/O，deferred 起点，`transfer_all` 与部分进度，abandon 无 invocation，OOM/注册异常无双释放，H/S/D 提供者与 noeh 钩子真实可用，安装后不回指源树，版本与文档相符。检查原测试名、预期错误诊断和用户示例。静态推演、实际运行、明确延期分开；不执行变异，不要求复刻历史取证。
- **预期**：只给 `RC07 PASS` 或 `RC07 BLOCK`。BLOCK 指明最小卡、事实/缺失与所需复测；PASS 明确平台、未跑项和用户已批准的边界。不能代签发布授权。缺现成记录优先核原生输出；确有必要重验时交还对应验证卡。

<a id="rc08"></a>
### [ ] RC08 · 本地候选提交（独立通过后另行授权）

- **前置**：RC07 PASS，用户明确允许本次提交与具体范围。没有授权即停止。仅限本地，不 push、不自动改写既有历史。
- **动作**：核 `git status --short`、`git diff --check` 及新增文件，逐项暂存批准内容，查看 `git diff --cached --stat`、`git diff --cached --check`、子模块 gitlink。构建产物、个人配置、额外取证数据和用户未授权草稿不入库。若源码、许可或配置与 RC07 有差异，先停回 RC01。
- **预期**：按用户的署名要求提交，不添加 `Co-authored-by`。检查 `git log -1 --format=fuller`、`git status --short --branch`、实际提交树及 `git submodule status`，记录提交 SHA。若自动注入联署或提交内容不符，报告后等授权，不自动改历史。不要为勾任务卡改变候选。

<a id="rc09"></a>
### [ ] RC09 · 对真实提交验收分发包

- **前置 / 证据**：RC08 或用户已提供且等同 RC07 输入的候选提交。`.gitattributes` 工作树内容不是已提交归档的证据。
- **动作**：仅在本次 `build/` 下使用新的空目录，用 `git archive --format=tar --prefix=mmsg_on_asio-1.0.0/ --output=build/mmsg_on_asio-1.0.0.tar <已核提交>`，`cmake -E tar tf build/mmsg_on_asio-1.0.0.tar` 查清单，原生 CMake 解包到新目录。检查 PUB04 的保留与排除项、许可、无内部路径、README 链接。不要假设 gitlink 自带 Asio。
- **验证 / 预期**：在解包源码上走 DOC02 的外部固定版路径，`BUILD_TESTING=OFF`、`MMSG_INSTALL=ON`、示例 ON；构建、安装、搬迁后，按 PKG05 用独立工程 `find_package(... 1.0 CONFIG REQUIRED)` 运行 2/2。安装包不得依赖解包树或有归档外的 CMake include；记录归档 SHA-256 和提交对应关系。任何差异退 PUB04 / PKG 对应卡并重新确认候选，不在归档里手改。

<a id="rc10"></a>
### [ ] RC10 · 最终放行与本地标签（用户决定）

- **前置**：RC07 独立通过、RC09 对同一提交通过、用户明确授权该 SHA 的 `v1.0.0` 标签；只允许提交不等于允许标签。执行前复核版本、提交、干净的发布输入及 `git tag --list v1.0.0`，已有同名标签即停。
- **动作 / 预期**：如获授权，用 `git tag -a v1.0.0 <已核提交> -m "mmsg_on_asio 1.0.0"`，核 `git rev-list -n 1 v1.0.0` 指向已验提交。无授权只报告就绪与限制；不强制覆盖、不推送、不创建托管 Release、不公开历史、不清除用户文件。远端发布另行授权。
