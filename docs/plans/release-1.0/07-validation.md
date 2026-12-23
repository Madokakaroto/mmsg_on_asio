# G07 · 可靠性、性能基线、Android 编译

[主计划](../release-1.0.md#dispatch) · [共用合同](../release-1.0.md#commands)。在 G01–G05 实现完成后进行，不必等许可证决策。本组建立可长期使用的目标；RC06 负责最终结果。没有 CI、另写的构建器、日志判分器或跨机器自动派发。只在已授权环境运行。

<a id="lab01"></a>
### [ ] LAB01 · 两棵互斥的 Sanitizer 树

- **前置 / 证据**：PORT05–06、CFG10。现有 Debug/Release 不含插桩，不能以普通 CTest 通过代替。ASan 与 TSan 不可在同一个程序混用。
- **改动**：`CMakePresets.json` 增加 Linux `asan-ubsan`、`tsan` 配置/构建/测试三联，独立 `build/sanitize/<preset>`，Ninja、Debug、测试 ON、串行、空选失败；保留旧入口。新增 `cmake/MmsgSanitizers.cmake`，`MMSG_SANITIZER=none|address-undefined|thread` 默认 none。仅顶层本项目原生 Linux GCC/Clang 测试，给目标 PRIVATE 编译和最终链接选项；`-fno-omit-frame-pointer`，分别 `-fsanitize=address,undefined -fno-sanitize-recover=undefined` 或 `-fsanitize=thread`。按需在 CTest 预设设运行库遇错失败，禁止吞报告。
- **边界**：可执行、实际运行的对象与配套共享库采用一致配置；不向用户 INTERFACE、Android 或检查特定链接错误的负例子工程注入 sanitizer。原生全量 CTest 仍包含旧负例，其通过只证明夹具行为。注意独立的全局分配探针与工具运行库可能冲突，遇冲突先报告具体目标，不偷偷排除。
- **验证 / 预期**：列三类预设，查两树真实编译及链接命令，普通 `debug`、父工程和安装目标不含 sanitizer。无支持的编译器或平台必须明确报不可用，不能静默退成普通 Debug。

<a id="lab02"></a>
### [ ] LAB02 · 验证插桩触达生产路径

- **前置 / 证据**：LAB01。重点是 op 释放、取消、slot0 之外的 reactor 挂起、协程和跨线程 drain；仅配置成功没有运行证据。
- **验证**：Linux x86_64 对下列各行执行一次，再将预设名替换为 `tsan`。若现有 GCC/Clang 工具链缺运行库，记录具体配置，不在用户机器擅自安装。

```sh
cmake --preset asan-ubsan
cmake --build --preset asan-ubsan --verbose
ctest --preset asan-ubsan -R "^mmsg[.](R05|R08|T08|T11|Q02|Q05|Q06|Q08|FM05|mode[.]rollback)$" -V
```

- **预期**：命中 10 项，正确退出、无 sanitizer 诊断，查看编译与链接行确实使用所选工具。`TSan` 运行库初始化失败、平台不支持和实际数据竞争分开报告；不要通过全局 suppression、永久跳测、调低次数解决。RC06 再跑全量，不能以这里的选测代替。

<a id="lab03"></a>
### [ ] LAB03 · 小批量可重复测量夹具

- **前置 / 证据**：G01–G05。SBO 的 32 槽 / 64 段是存储阈值，FM03 的预热、arena、已排队收包只证明特定窗口。源码值初始化不等于优化后可观测开销。
- **改动**：顶层可选 `MMSG_BUILD_BENCHMARKS=OFF`，开启后 `benchmarks/CMakeLists.txt` 建 `mmsg_bench`，不增加对外依赖。`benchmarks/main.cpp` 定义 `case_spec`（路径、批量、包长、轮数）、`sample`（成功报文、字节、耗时、错误）、`run_case`、`verify_datagrams`。单进程 IPv4 回环，使用序号和不同尾字节核对，严格控制每轮在途量；预分配并预热，`steady_clock`，有界等待、无永久阻塞，错包/少包/超时返回非零。每次打印实际样本，不能把投递数当完成数。
- **范围**：同一接收工作负载，先准备好本轮报文，计时区间仅包括接收至本轮完成；校验及补包在区间外。首卡实现原生 Asio 逐包 `receive_from` 对照，参数 `--quick` 固定小样本、`--baseline` 跑正式组合。保证接收缓冲足够，容量不满足先报原因，不把丢包算吞吐。
- **验证 / 预期**：`cmake --preset release -DMMSG_BUILD_BENCHMARKS=ON`，构建目标。仅原生且测试、基准均开启时注册 `mmsg.bench.quick`（30 秒）和 `mmsg.bench.baseline`（180 秒），两者均标记 `benchmark`，经 CTest 分别传入两种参数。测 Release `bench.quick`，正确条数和字节数、用时正、无固定吞吐阈值。

<a id="lab04"></a>
### [ ] LAB04 · 同一工作负载增加三条接收路径

- **前置 / 证据**：LAB03。不能把原生 Linux 一次 `recvmmsg` 与 Windows 聚合回调当成相同系统调用次数。
- **改动**：`benchmarks/receive.cpp` 提供 `run_native_batch`（仅 Linux，`recvmmsg`，真实返回 k，处理 EINTR、EAGAIN 与截止时间）、`run_sync_some`、`run_async_some`。共享 LAB03 发送与结果验证；每次按实收 k 推进，异步从第一次发起测到最后一次完成，包含事件循环派发，不含上下文创建。等待期间使用有界控制；缓冲区、描述符与 handler 活到结束，不重复启动同向操作。
- **验证 / 预期**：原生 Windows 三条、Linux 四条路径都完成；批量 1、4、16、32、33，负载 64、1200 字节，`--quick` 至少覆盖 1、32、33 与所有适用路径。每个样本接收条数、字节数、序号、来源相符，无截断；不因某条路径较慢而失败。Windows 不注册假装成功的 Linux 系统调用。

<a id="lab05"></a>
### [ ] LAB05 · 记录基线方法与优化决策

- **前置 / 证据**：LAB04。缺少可比环境时，不在代码注释里写性能倍率，也不把构造对象的理论大小当实测流量。
- **改动**：`docs/benchmark.md` 简述如何以 Release 非插桩构建运行、平台与 CPU/编译器、样本参数、预热、计时边界和统计方式。`--baseline` 固定每条路径至少 5 个有效采样，输出每样本实际完成量、耗时及中位数（ns/报文或报文/s）；一次错误样本即报告，禁止静默丢弃。只保留可复现的方法，原始数据按需看 CTest 输出。
- **验证 / 预期**：`ctest --preset release -R "^mmsg[.]bench[.](quick|baseline)$" -V`。抽一组按计数和时间核对换算。只比较同机同配置同负载。本轮结论默认“建立基线，保留初始化”；若数据支持进一步实验，另提优化卡验证未初始化读取、结果和性能，不在本卡改 `small_array`。

<a id="lab06"></a>
### [ ] LAB06 · Android 交叉构建入口与模板实例化

- **前置 / 证据**：CFG01、PKG07、DOC02。消费者与模板对象来自不同 CMake 源入口。使用 bootstrap 中的 NDK r30、CMake 3.31.10 和 Ninja 1.13.2，`<NDK>` 换为 NDK 绝对目录。若 Ninja 未加入 `PATH`，为两条配置命令指定 `-DCMAKE_MAKE_PROGRAM=<Ninja>`。下例使用开发树，RC05 另选空目录。

```sh
cmake -S tests/consumer -B build/android/consumer -G Ninja "-DCMAKE_TOOLCHAIN_FILE=<NDK>/build/cmake/android.toolchain.cmake" -DANDROID_ABI=arm64-v8a -DANDROID_PLATFORM=android-24 -DCMAKE_BUILD_TYPE=Release -DBUILD_TESTING=OFF
cmake --build build/android/consumer --target consumer_header_only consumer_separate --verbose
cmake -S . -B build/android/native-tests -G Ninja "-DCMAKE_TOOLCHAIN_FILE=<NDK>/build/cmake/android.toolchain.cmake" -DANDROID_ABI=arm64-v8a -DANDROID_PLATFORM=android-24 -DCMAKE_BUILD_TYPE=Debug -DBUILD_TESTING=ON -DMMSG_INSTALL=OFF
cmake --build build/android/native-tests --target mmsg_algorithms mmsg_algorithms_versioned mmsg_batch_layout mmsg_connected --verbose
```

- **核查**：用 NDK 的 `llvm-readelf -h --dyn-syms --wide` 看两份实际消费者，目标 AArch64、API 24 编译参数、`sendmmsg/recvmmsg` 来自目标 libc。用 `llvm-nm -C` 在四个 Debug 对象核 `run_g13`（普通/版本命名空间）、`run_d10`、`run_c07`。若目标只要求编译而某测试程序存在与产品无关的链接依赖，应提供正式 OBJECT 目标并记录范围；不得把对象编译等同消费者链接。
- **预期**：消费者头文件/分离两模式 compile+link，模板覆盖独立列出。若缺 NDK 交接 `NOT-RUN`。用户文档只写已验证范围，必要时更新 `docs/building.md` 的交叉命令。**不执行 Android 二进制、不在宿主跑其 CTest、不碰设备**。
