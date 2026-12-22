# UDP mmsg 执行入口

> **2026-12-22 · [FINAL-R4 候选 F：FX06-FINAL PASS](../flash-final.md#r4-decision) · [FX07 已授权并记录](../flash-final.md#fx07)**。用户已接受 [FA10-C 四项一次性例外](../flash-final.md#fa10-c-handoff)，[项目纪律](../../../CLAUDE.md)不变。候选摘要与各平台结果见[主计划](../udp-mmsg-extension-plan.md#current-status-2026-12-22)和 [FINAL-R4 复核记录](../flash-final.md#r4-review)。FX07 仅做文档收尾，未改代码、未重建、未补跑、未重冻；Android 运行 NOT-RUN，历史失败和例外保留。

> **本轮 5/5 PASS**：[J03-FA4](08-acceptance.md#j03-fa4)、[G11-FA4](07-algorithms.md#g11-fa4)、[C05-FA4](06-connected.md#c05-fa4)、[I07-FA4](05-iocp.md#i07-fa4)、[G04-FA4](07-algorithms.md#g04-fa4)。各卡尾注明双配置实值和失败出口。历史复选框及“下一张”保留原样，不代表待执行。

> [构建追补](../flash-build.md#dispatch)已通过，日常统一使用 [CMake Presets 和 CTest](../flash-build.md#commands)。[FX06-R7](../flash-fix/14-fx06-r7.md#r7-results) 保留历史 BLOCK，不是新产品验收前置。[FX07](../flash-final.md#fx07) 已于 2026-12-22 获得用户另行授权并完成记录。下方为历史派发和实现合同，不代表当前待执行任务。

## R6 原派发记录

> **当前整改入口（2026-12-18 第六次复审）**：[FX06-R5 BLOCK、逐卡结果与 R6 顺序](../flash-fix/13-fx06-r6.md)。首卡 [FX01-R6A](../flash-fix/07-delivery.md#fx01-r6a)，只改两条 X04 样本。D10 已通过，后续只修既有 FE 工具并重新冻结、复验。只执行指定续卡；Flash 前 10 张交接后停，第 11 张独立复审，FX07 未授权。

## 历史入口与原实现合同

> **当前整改入口（2026-12-18 第五次复审）**：[FX06-R4 BLOCK、4 张工作卡 PASS 与 R5 派发顺序](../flash-fix/11-fx06-r5.md)。首卡 [FX01-R5A](../flash-fix/07-delivery.md#fx01-r5a)。本轮不再改 I06 或 G13，双端用[同一套 FE 取证卡](../flash-fix/12-evidence.md)。只执行指定 R5 子卡，不恢复生产修改权限，交接三端证据后停止。

> **当前整改入口（2026-12-18 第四次复审）**：[FX06-R3 BLOCK、11 张工作卡保留 PASS 与 R4 派发顺序](../flash-fix/10-fx06-r4.md)。首卡 [FX01-R4A](../flash-fix/07-delivery.md#fx01-r4a)。只执行指定 R4 子卡；旧卡仅供查合同，不恢复生产修改权限。修复者交接三端证据即停。

> **当前整改入口（2026-12-18 第三次复审）**：[FX06-R2 BLOCK、22 张保留 PASS 与 R3 执行顺序](../flash-fix/09-fx06-r3.md)。从 [FI02-R3A](../flash-fix/02-api.md#fi02-r3a) 开始。只按目标 R3 子卡追加的范围和前置执行；下面 R2、FB01、B01 均为历史入口，不恢复生产改动权限，不自签 FX06。

> **已有实现的当前整改入口（2026-12-18）**：[FX06 第二次复审结果、保留的 PASS 与 R2 派发顺序](../flash-fix/08-fx06-r2.md)。本轮由 [FL04-R2](../flash-fix/03-lifetime.md#fl04-r2) 开始，只执行指定的 R2 子卡；下方原执行卡、旧起点和生产改动权限均不重新派发。

**已有实现的整改从 [Flash 修复计划 FB01](../flash-fix/README.md#fb01) 开始。** [首次审查](../../reviews/2026-12-17-flash-review.md)结论为 BLOCK。下文 B01 等是原实现卡，用于查合同、测试名和验收标准，不代表需要重新实现。

本目录是[主计划 v0.6](../udp-mmsg-extension-plan.md)的实施附件。制定时 M0 已通过 Windows x64 Debug，首次实现从 B01 开始。只按用户指定的阶段和卡号工作，不因读到下一张卡而扩大范围。

## 给执行模型的指令

> 只执行 `<ID>`。先读本页、该卡所在小节及其列出的源码；核对前置卡在当前平台的证据。先写能区分正确/错误行为的最小测试，再实现指定函数。只改该小节对应的生产文件、该组测试和注册项。不顺手重构，不实现下一卡，不修改 Asio。运行单卡与回归，报告证据。接口冲突、前置未满足或需要改合同就停下，列出具体冲突，不自行替换架构。

每条复选框是一张卡，**不是把整篇交给一次对话**。卡上的“→”右边是验收，不是设计建议。组内按编号依次执行，默认依赖同组前一张；组首的依赖、平台和文件范围见下。平台专属卡只需当前平台前置；另一平台仍为 NOT-RUN，不能据此宣布双后端通过。共享代码修改在另一平台补跑。

## 去哪里找代码和任务

1. **M1 · 接触原生对象**：[01 对象](01-object.md) `B`（前置 M0）。先证明 `socket → io_object_impl → implementation_type&`，再核对当前后端启动签名。失败即停。
2. **M1 · 单轮收发**：[02 批处理](02-batch.md) `D`（B 后，描述符、结果、SBO），`P`（D 后，epoll 平台）或 `W`（D 后，Windows），`S`（对应 P/W 后，同步重试）。回到 [01 对象](01-object.md) `V`（S 后，Service、view、同步闭环）。
3. **M1 · 异步链**：[03 公共完成](03-async.md) `A`（V 后），然后 [04 epoll](04-reactive.md) `R` 或 [05 IOCP](05-iocp.md) `I`。回到 [03 公共发起](03-async.md) `U`（对应 R/I 后），最后 [08 验收](08-acceptance.md) `J`（U 后）。M1 验收后等待下一次授权。
4. **M2 · 方向与协程**：[06 已连接及 token](06-connected.md) `C`（J 后）再 `T`。沿用已验证的两后端，不发明第二套协程接口。
5. **M3 · 多轮**：[07 组合](07-algorithms.md) `G`（T 后，步长、同步、异步、特征转发），`Q`（G 后，取消、关闭与真实 UDP）。
6. **M4 · 交付**：[08 验收](08-acceptance.md) `X`（Q 后，真实实例化、跨平台、多 TU 和干净消费者）。平台缺失明确记录，不能用模拟通过替代。

主计划规定对外行为和门禁，分册规定内部签名、文件和测试。若二者冲突先停。每组只允许在实现该卡符号时增加必要 include、声明和定义；测试卡不改变生产行为。导出公共入口时才改 `include/mmsg/mmsg.hpp`。M4 的构建例外见 X 组。

## 一条真实调用链

以 `view.async_recvmmsg_from_some(msgs, token)` 为例：

1. 构造 view 时经 `socket_probe::object(socket)` 取得 **原来的** `io_object_impl&`。其 `get_implementation()` 是发给 Service 的对象；`get_service()` 是原生 SocketService，**不是**扩展 Service。二者在同一 context 中。
2. 调用 API 时把范围变成借用 `span`；`async_initiate` 持有 `initiate_some` 的值。此时可以销毁临时 view。`deferred` 尚未分配 op、校验 socket 或读取队列。
3. token 真正启动时，`initiate_some::operator()` 把可移动 handler、span、flags、executor 和原 impl 交给缓存的 `service.async_some<recv_from>`。Service 只做协调；不拥有 socket，不自建队列。
4. Service 分配一次 handler op。epoll 让原 reactor 驱动 `do_perform`；IOCP 先批处理，只有零进度阻塞才将第 0 项交给 Winsock。系统调用数组在尝试结束后销毁，异步结果元数据仍属于 op。
5. `do_complete` 区分正常派发与销毁。正常才提交成功前缀，移动 work/handler，释放 op，再按关联执行器交回 `(ec, 报文数)`。协程由 Asio token 恢复，扩展不持有 coroutine handle。组合算法把自身当作下一轮 handler，只有最终一次交回外层。

## 固定符号和参考边界

分册中的签名是 C++20 设计简写，省略模板声明、限定名和默认 special members；不是复制后直接编译的头文件。`P` = `asio::ip::udp`（保留 Protocol 模板位），`E` = executor，`M` = 单个可写描述符，`H` = 实际 `Handler`，`K` = 编译期 `kind`，`F` = `asio::socket_base::message_flags`，`EC` = `asio::error_code`，`N` = `std::size_t`，`A` = `::asio::detail`，`SO` = `A::socket_ops`，`Sig` = `void(EC,N)`。`span<M>` 总是动态 extent。内部类型在 `::asio::mmsg::detail`，公共类型在 `::asio::mmsg`，算法和 `associator` 特化按 Asio inline namespace 放置。文件相对 `include/mmsg/`，原生参考相对 `third_party/asio/include/asio/`。

参考了 `rdma_on_asio` 的 `5a297fe`，**不要求执行者具备该仓库**。实现依据仍是固定的 Asio 1.38.2（`8806a6803cde7054c3049d3666d3ec36786568c5`）。参考点及区别：

- `ibv/ibv_queue_pair.hpp::async_send/async_recv`：借鉴预绑定服务和 `async_initiate`；这里不拥有 impl、不捕获 `[this]`、没有手工 CQ 轮询。
- `nd/detail/nd_service_verbs.hpp::async_send/do_post_send`：借鉴 `op::ptr` 和“立即完成/已交给后端”的分支；UDP 空负载不能像空 SGE 那样跳过。
- `detail/rdma_verbs_op.hpp` 与 `detail/rdma_op_send.hpp`：借鉴无 handler 的执行层和持有 handler/work 的完成层；这里用原生 `reactor_op` 或 IOCP `operation`，不复制 CQ、wr_id 或队列。
- `detail/small_sglist.hpp`：保留内联/溢出可观察性，先确定容量再写指针，避免扩容使先前报文的分段指针失效。
- `detail/move_accept_handler.hpp`：参照两种 `associator::get`；组合操作的取消必须先经过自己的过滤器。
- `tests/unit/rdma/ops.cpp`、`tests/sepcomp/`、`include/rdma/impl/src.hpp`：直接测 op 的 `complete/destroy`，再测真实上下文、多 TU。不要引入 RDMA 测试框架、设备或外部 include 路径。

## 每张卡如何验收

同组共用 `tests/<名称>.cpp`、目标 `mmsg_<名称>` 和 `main(argc,argv)`，按 ID 选择用例，未知 ID 返回失败。组与名称固定如下：

- B `socket_bridge`、D `batch_layout`、P `posix_batch`、W `winsock_batch`、S `sync_ops`、V `socket_view`。
- A `op_lifetime`、R `reactive_ops`、I `iocp_ops`、U `async_view`、J `udp_loopback`。
- C `connected`、T `tokens`、G `algorithms`、Q `composed_loopback`。C09 单独用 `allocation_probe` 避免替换全局分配器影响其他用例；G14 单独用 `separate_smoke` 保持编译宏隔离。X 见交付分册。

每组首卡在 `tests/CMakeLists.txt` 注册可执行目标，仅链接 `mmsg::mmsg`；每卡追加 `add_test(NAME mmsg.B01 COMMAND mmsg_socket_bridge B01)` 形式的测试及 TIMEOUT（默认 10 秒，真实大批次 30 秒）。P/R 仅 epoll，W/I 仅 Windows。B、J 等共用组内的平台断言用条件编译，禁止把空函数注册成 PASS。共用夹具见[验收约定](08-acceptance.md)。已有 M0 测试名不变。

```sh
cmake --preset debug
cmake --build --preset debug
ctest --preset debug -R "^mmsg[.]B01$"
ctest --preset debug
```

将 `B01` 替换为当前卡。初次配置 MSVC x64 按[项目 README](../../../README.md)指定生成器。先记录未实现时的编译错误或失败断言，再验证实现；纯检查卡记录命令输出，不编造 RED。单卡必须匹配且实际执行；零匹配、SKIP、超时、失败、NOT-RUN 分列。每次汇报：

```text
ID | 候选版本或工作树 | Asio SHA | 平台/架构/工具链/模式
入口与改动文件 | RED 或基线 | 单卡结果 | 回归结果 | 未跑项/阻塞原因
收尾检查 | 本卡新增与清理（含忽略目录） | 保留与遗留原因
```

进度以分册复选框和对应验收证据为准，不维护第二份任务列表。只有获得记录进度的授权才勾选并在卡下附证据；平台证据不完整时只附已测范围。恢复时找当前授权组第一个没有本平台证据的 ID，先复跑其前置。阶段关闭前必须独立只读复核新增或实改测试，未纠正的 BLOCK 不得跨阶段。
