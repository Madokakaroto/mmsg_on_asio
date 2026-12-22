# 工程纪律

## 构建与测试

在仓库根目录依次执行，前一步成功再继续。首次配置时，第一条命令在 Windows x64 追加 `-G "Visual Studio 17 2022" -A x64`，在 Linux 追加 `-G Ninja`。

```sh
cmake --preset debug
cmake --build --preset debug
ctest --preset debug
```

- Release 将 `debug` 换成 `release`；`default` 仅用于兼容性验证。Android 只交叉构建，不在宿主运行产物。
- Debug 分组：`ctest --preset smoke`、`ctest --preset negative -V`、`ctest --preset stress --repeat until-fail:20`。
- 单项：`ctest --preset debug -R "^mmsg[.]J09$" -V`。消费者：`cmake --build --preset debug --target mmsg_check_consumers`。

## 故障定位

日常直接看终端，按需用 `--output-log` 或 `--output-junit` 留档。从首条相关诊断定位问题，在授权范围内修复后复测，不盲目重试。正式验收遵守指定的停止条件。

1. 配置：查 `CMake Error` 的文件和行号，核对生成器、编译器和 Asio 路径。
2. 编译：查失败目标、源文件和首条编译错误；构建命令加 `--verbose` 可看完整参数。
3. 链接：查缺失或重复的符号及对应编译单元。负例由 CMake 夹具核对失败阶段和诊断。
4. 运行：从 CTest 用例名查[测试注册](tests/CMakeLists.txt)和 C++ 断言。失败应输出场景、期望和实值；信息不足时优先完善正式测试的诊断。

## 工程边界

- 以 CTest 退出码和实际执行结果为准。`-N`、空选、跳过、未运行不算通过，分组不替代全量。
- 直接编辑目标文件，不写临时脚本改码、构建、跑测、清理或重判日志，包括内联脚本。
- `build/` 只放可再生成的产物，工程必须能从空目录构建和测试。清理自己产生的临时文件，不擅自删除已有文件或覆盖他人改动。
