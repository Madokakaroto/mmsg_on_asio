# mmsg_on_asio · 1.0 主计划

**2026-12-22 · 计划就绪，尚未施工。** 起点 `main@12d044b`，standalone Asio 1.38.2（`103802`，`8806a6803cde7054c3049d3666d3ec36786568c5`）。8 组共 56 张卡，含核查、独立复审和授权操作，非 56 个功能。首卡 [API01](release-1.0/01-api.md#api01)。写计划不等于授权实现、删除、提交或打标。

目标：既有 UDP 批处理库能被外部 C++20 工程直接使用；接口语义可查、编译模式跟随 Asio、安装包可搬迁、三类平台的实测边界清楚。保留现有 view → service → op、IOCP / epoll、原语 / 组合两层。历史[主干合同](udp-mmsg-extension-plan.md)仍是未变行为的依据；[本轮审查稿](../reviews/2026-12-22-1.0-release-review.md)是问题来源，不是施工指令。旧轮次的派发、签收、临时路径及取证要求不继承。

<a id="dispatch"></a>
## 1. 派发入口

每次先读 [CLAUDE.md](../../CLAUDE.md)、[agent.md](../../agent.md)、本页和当组卡。以下是单人推荐顺序；**卡内前置是硬依赖**。只做用户指定的卡或组，未指定范围时建议一次一组，组末交接。其他组已完成的工作不要重做。

1. [G01 · API 契约与 flags](release-1.0/01-api.md)（6）。先消除会发出真实 I/O 的错误输入。
   - [API01](release-1.0/01-api.md#api01) → [API02](release-1.0/01-api.md#api02) → [API03](release-1.0/01-api.md#api03) → [API04](release-1.0/01-api.md#api04) → [API05](release-1.0/01-api.md#api05) → [API06](release-1.0/01-api.md#api06)
2. [G02 · Asio 编译模式](release-1.0/02-config.md)（10）。依赖 G01。分离入口与现有消费者须同卡迁移。
   - 入口和内存：[CFG01](release-1.0/02-config.md#cfg01) → [CFG02](release-1.0/02-config.md#cfg02) → [CFG03](release-1.0/02-config.md#cfg03) → [CFG04](release-1.0/02-config.md#cfg04) → [CFG05](release-1.0/02-config.md#cfg05)
   - 六种模式：[CFG06](release-1.0/02-config.md#cfg06) → [CFG07](release-1.0/02-config.md#cfg07) → [CFG08](release-1.0/02-config.md#cfg08) → [CFG09](release-1.0/02-config.md#cfg09) → [CFG10](release-1.0/02-config.md#cfg10)
3. [G03 · 版本、可移植性与追踪](release-1.0/03-portability.md)（8）。依赖 G02 的目标、宏和回滚路径。
   - 公开头：[PORT01](release-1.0/03-portability.md#port01) → [PORT02](release-1.0/03-portability.md#port02) → [PORT03](release-1.0/03-portability.md#port03)
   - 工具链：[PORT04](release-1.0/03-portability.md#port04) → [PORT05](release-1.0/03-portability.md#port05) → [PORT06](release-1.0/03-portability.md#port06)
   - 追踪：[PORT07](release-1.0/03-portability.md#port07) → [PORT08](release-1.0/03-portability.md#port08)
4. [G04 · 版本与 CMake 交付](release-1.0/04-package.md)（7）。使用 G02 模式和 G03 门禁，不改变父工程。
   - 生产者：[PKG01](release-1.0/04-package.md#pkg01) → [PKG02](release-1.0/04-package.md#pkg02) → [PKG03](release-1.0/04-package.md#pkg03) → [PKG04](release-1.0/04-package.md#pkg04)
   - 独立消费者：[PKG05](release-1.0/04-package.md#pkg05) → [PKG06](release-1.0/04-package.md#pkg06) → [PKG07](release-1.0/04-package.md#pkg07)
5. [G05 · 用户文档与可运行示例](release-1.0/05-docs.md)（5）。依赖已定 API、模式和包用法。根 README 只留概览与指路。
   - [DOC01](release-1.0/05-docs.md#doc01) → [DOC02](release-1.0/05-docs.md#doc02) → [DOC03](release-1.0/05-docs.md#doc03) → [DOC04](release-1.0/05-docs.md#doc04) → [DOC05](release-1.0/05-docs.md#doc05)
6. [G06 · 授权与发布范围](release-1.0/06-distribution.md)（4）。先确认许可与署名；仓库公开和制品打包分开处理。无授权不删除、不改历史。
   - [PUB01](release-1.0/06-distribution.md#pub01) → [PUB02](release-1.0/06-distribution.md#pub02) → [PUB03](release-1.0/06-distribution.md#pub03) → [PUB04](release-1.0/06-distribution.md#pub04)
7. [G07 · 可靠性与性能基线](release-1.0/07-validation.md)（6）。依赖 G01–G05；G06 等授权时可先派本组。无 CI 依赖。
   - [LAB01](release-1.0/07-validation.md#lab01) → [LAB02](release-1.0/07-validation.md#lab02) → [LAB03](release-1.0/07-validation.md#lab03) → [LAB04](release-1.0/07-validation.md#lab04) → [LAB05](release-1.0/07-validation.md#lab05) → [LAB06](release-1.0/07-validation.md#lab06)
8. [G08 · RC 与正式发布](release-1.0/08-release.md)（10）。五张实测卡共用同一候选，可分别派发；**RC07 为独立只读复审，RC08 提交、RC10 标签须分别明确授权**。不推送。
   - [RC01](release-1.0/08-release.md#rc01) → [RC02](release-1.0/08-release.md#rc02) / [RC03](release-1.0/08-release.md#rc03) / [RC04](release-1.0/08-release.md#rc04) / [RC05](release-1.0/08-release.md#rc05) / [RC06](release-1.0/08-release.md#rc06)
   - 五卡齐备 → [RC07](release-1.0/08-release.md#rc07) → [RC08](release-1.0/08-release.md#rc08) → [RC09](release-1.0/08-release.md#rc09) → [RC10](release-1.0/08-release.md#rc10)

**建议首条派发词**：先读 `agent.md` 和 `docs/plans/release-1.0.md#dispatch`，只执行 G01 的 API01–API06，按卡验证并报告通过、首错与未跑项。不要进入 G02、提交或清理旧文件。

<a id="policy"></a>
## 2. 已定边界与真正待决事项

- 只用 CMake ≥3.21、Presets、CTest 和项目内正式 C++ / CMake 夹具。暂缓 CI/CD；不新增 Python、临时构建/解析脚本、证据平台或台账。旧测试不按文件重写；禁止修改 Asio、模拟内核完成、削弱断言或改超时换绿。
- 对齐 Asio：默认 Header-only，`ASIO_SEPARATE_COMPILATION`，`ASIO_DYN_LINK`，各自再分异常开/关。共用 `ASIO_DECL`、`ASIO_SOURCE`、`ASIO_NO_EXCEPTIONS`。本库不再代编 Asio；提供与宿主共建共享库的用法，不另造 `mmsg.dll` 或承诺跨编译器 ABI。支持的 Asio 基线固定到 1.38.2。
- Windows x64 IOCP、Linux x86_64 / AArch64 epoll 走原生测试。Android arm64-v8a / API 24 定为 **Tier-2 交叉编译链接**，基线采用 bootstrap 的 Windows x64 工具链（NDK r30、Clang 21.0.0、CMake 3.31.10、Ninja 1.13.2）。Android 14 / API 34 容器的开发运行结果单独记录，正式交叉构建按 RC05 验收。
- 用户确认自有代码使用与 Asio 相同的 BSL-1.0，版权署名见 `NOTICE`，GitHub 仓库已由用户公开。源码包按 PUB03–04 核查和归档。
- `is_open()`、`native_handle()` 先评估，不默认扩展接口。SBO 优化必须有测量依据；1.0 不承诺性能提升、全局零分配、全局 OOM 可恢复。先保持当前开发版本，RC01 才把**受测内容**升为 `1.0.0`，不得验收完再改版本。

<a id="coverage"></a>
## 3. 审查覆盖索引（5 + 6 + 2）

下列为去向，不是 PASS。每项都能追到实现或明确不做的原因及验收卡。技术纠偏以本页与对应卡为准，原审查稿保留。

- [P0-1](../reviews/2026-12-22-1.0-release-review.md#p0-1) → PUB01–02、RC09：许可、版权、SPDX 和第三方分发。
- [P0-2](../reviews/2026-12-22-1.0-release-review.md#p0-2) → CFG01–02、CFG07–10：宏顺序、宿主独立实现、真实动态链接；Windows 不伪造 mmsg 外联符号。
- [P0-3](../reviews/2026-12-22-1.0-release-review.md#p0-3) → PKG01–07、RC01、RC09：版本、外部依赖、安装导出、干净消费与搬迁。
- [P0-4](../reviews/2026-12-22-1.0-release-review.md#p0-4) → LAB01–02、LAB06、RC02–06：保留平台、压力和 Sanitizer 实测；**CI/CD 延后**，不把手动运行说成 CI。
- [P0-5](../reviews/2026-12-22-1.0-release-review.md#p0-5) → PUB03–04、RC09：区分仓库脱敏、归档排除、历史可见性。重新按 Git 清单核对，不依赖报告中的文件统计。
- [P1-1](../reviews/2026-12-22-1.0-release-review.md#p1-1) → PORT01：两处函数式宏风险；`std::min<N>` 属常量复用问题。
- [P1-2](../reviews/2026-12-22-1.0-release-review.md#p1-2) → PORT02、PKG02、PKG06：实际包含的 Asio 头是最终判据，不靠 CMake 缓存推断。
- [P1-3](../reviews/2026-12-22-1.0-release-review.md#p1-3) → CFG03–10：内部分配失败传播、异常回滚、宿主钩子、无异常真实运行。
- [P1-4](../reviews/2026-12-22-1.0-release-review.md#p1-4) → PORT03–06、RC02–04：musl 字段类型、ASCII、编译器警告和生成器配置。
- [P1-5](../reviews/2026-12-22-1.0-release-review.md#p1-5) → PORT07–08：追踪创建、完成和真实调用；abandon 不记录 invocation；错误位置按上游宏处理。
- [P1-6](../reviews/2026-12-22-1.0-release-review.md#p1-6) → API06、DOC01–05：用户合同、独立示例、变更日志。原生 UDP 截断不保证报 `message_size`。
- [P2-1](../reviews/2026-12-22-1.0-release-review.md#p2-1) → API06、PORT03、DOC01：状态查询取舍、空桩、双命名空间。
- [P2-2](../reviews/2026-12-22-1.0-release-review.md#p2-2) → LAB03–05、RC06：只建立对照基线，未证实收益前不删初始化。
- 补充项：API02–05 解决 flags 高位丢失，API06 / DOC01 固化延迟借用和取消边界，PKG05–07 验证脱离源码树的安装消费。

<a id="commands"></a>
## 4. 卡片共用执行合同

默认路径相对仓库根；`detail/`、`impl/` 等本库头文件简写相对 `include/mmsg/`，上游 `asio/` 头相对 `third_party/asio/include/`。卡中命名的新文件、函数、目标与用例是**待实现设计**，不是现存入口。新测试须在同卡接入 `tests/CMakeLists.txt` 或指定子工程；已有测试按原入口扩展。允许为本卡注册、包含和对应测试做最小联动。不得把新用例塞进旧 ID 冒充原覆盖。每卡先查相关源码及已有测试，再实现，不按过期行号替换。

**原生命令速记**（不是新脚本）：首次按平台选一条配置；之后根构建变化重新配置。`debug` 可整体换 `release`，目录不能混用。上一步成功再执行下一步。

```sh
cmake --preset debug -G "Visual Studio 17 2022" -A x64
cmake --preset debug -G Ninja
```

```sh
cmake --build --preset debug
ctest --preset debug -R "^mmsg[.](D04|G05)$" -V
ctest --preset debug
ctest --preset negative -V
ctest --preset stress --repeat until-fail:20
cmake --build --preset debug --target mmsg_check_consumers
```

- **测 `D04, G05`** 表示先构建再按上例精确替换 `D04|G05`，点号写 `[.]`，不按子串选；列出完整名字的用例不重复加 `mmsg.`。可用 `--target` 缩小构建，但须覆盖所测全部目标。**矩阵**指最后一条。**全量**指对应配置无过滤 CTest，`-N` 只用于先核名单。日常按卡选子集，组末 `git diff --check`、核对新增文件和本组结果；不用每张卡重跑所有平台。
- **结果**：CTest 必须命中目标名且实跑，`rc=0`、零失败/跳过/禁用/超时；OFF 组仅检查构建和零注册。负例由正式夹具检查预期阶段与特定诊断，外层 CTest 应成功。断言 Release 生效，失败打印用例、场景、期望与实值并非零退出；异步用例有 CTest 超时，必要时加取消式 watchdog，禁止睡眠猜测进度。关注条数、元数据、回调和错误类别，不把日志标点、随机端口、地址写成合同。
- **按环境交接**：开发卡至少验证本机适用分支。缺另一端只标该分支 `NOT-RUN → RCxx`，不得签为跨平台 PASS；可继续不依赖缺失结果的卡。平台代码可按卡实现并在本机查隔离；只有验证的卡无该环境时直接移交。**只能递延实测，不能递延下游依赖的实现**。必需平台缺测会阻断 RC07。不得擅自连接设备、安装工具链、下载依赖或向远端写文件。
- **异常和返工**：开发中本卡新测可先红后绿；首个非预期失败先定位，范围内修正后重测，超出范围只退最小责任卡，不批量返工。正式 RC 失败停该候选，按 RC01 判定复测面。用户未授权时不改验收口径、历史结论和本计划复选框，不提交、不打标。
- **交接**：在对话中给 `卡号｜修改文件/决策｜实际命令和结果｜未跑/首错｜下一卡` 即可。必要时引用 CTest 原生日志，输出限本轮 `build/`；不要求新证据目录、逐行抄日志或另写验证器。通过由断言、退出码和独立复核决定，不由材料数量决定。
