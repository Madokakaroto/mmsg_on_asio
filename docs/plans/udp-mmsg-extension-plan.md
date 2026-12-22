# mmsg_on_asio：Asio UDP `sendmmsg` / `recvmmsg` 跨平台扩展计划

> **1.0 迭代入口**：[Release 1.0 主计划与八组执行卡](release-1.0.md#dispatch)。从 API01 开始；以下为已实现版本的技术合同与历史验收，不按旧派发顺序重做。

> **2026-12-22 · [FINAL-R4 候选 F：FX06-FINAL PASS](flash-final.md#r4-decision) · [FX07 已授权并记录](#current-status-2026-12-22)**。诊断卡 5/5、17 类反例及三端规定范围均通过，Android 运行 NOT-RUN。用户已接受 [FA10-C 四项交接偏差](flash-final.md#fa10-c-handoff)为本轮一次性例外，并另行明确授权 [FX07](flash-final.md#fx07) 文档收尾。本轮未改代码、未重建、未补跑、未重冻，未提交或发布。

<a id="current-status-2026-12-22"></a>
### 当前状态（2026-12-22，FX07 记录）

- **候选与复核**：候选 F 的 SHA-256 为 `195560263cedde8e92237cdb347f58a5be864a49a0418415c92622a78c83b29b`（736 项 = 695 文件 + 41 目录）；Asio 1.38.2 `8806a6803cde7054c3049d3666d3ec36786568c5`。独立复核者终判 `FX06-FINAL PASS`，各平台实测结果、原初判及例外见 [FINAL-R4 复核记录](flash-final.md#r4-review)。历史临时路径仅标注当时的来源，日常构建与测试见[工程说明](../../agent.md)。
- **边界**：本记录只关闭已获授权的 FX07 文档收尾，不批量勾选历史任务卡；M0 记录（§7）和首次审查历史原样保留。Android 仅编译链接、运行 `NOT-RUN`；Linux x64 不代签；不声称业务吞吐收益。[FA10-C 四项交接偏差](flash-final.md#fa10-c-handoff)的一次性例外仅适用于候选 F。FX07 文档收尾由用户另行明确授权，两者相互独立。
- **验收后维护**：[工程整理与纪律复核](flash-fix/16-closeout.md#dispatch)单独列卡，不改变候选 F 的验收范围。

> **历史边界**：[构建收口及两张追补](flash-build.md#dispatch)已通过，日常用 [CMake Presets + CTest](flash-build.md#commands)。[R6 的 17 类产品反例](flash-fix/14-fx06-r7.md#counterexamples)均通过；[FX06-R7](flash-fix/14-fx06-r7.md#r7-results) 仍为 BLOCK。旧 FE 工具与历史回传缺口归档，不作为新候选的前置，不转签旧结果。

> **历史整改入口**：[R5 独立复审结果与 R6 派发清单](flash-fix/13-fx06-r6.md)，从 [FX01-R6A](flash-fix/07-delivery.md#fx01-r6a) 开始。FX06-R5 BLOCK；本轮仅修两个 X04 样本和既有 FE 取证工具，重新冻结、三端复验后交独立复核者。未发现新增生产缺陷，不改变验收合同，FX07 未授权。

> **历史入口**：[R4 独立复审结果与 R5 派发清单](flash-fix/11-fx06-r5.md)，从 [FX01-R5A](flash-fix/07-delivery.md#fx01-r5a) 开始。FX06-R4 BLOCK；本轮只修两处测试判据、新增 [FE 共享取证卡](flash-fix/12-evidence.md)并重新冻结复验。下文 FB01、B01 是历史起点，不改变生产合同和阶段验收结论。

**首次实现审查：BLOCK（2026-12-17）。** 工作树已有 M1～M3 实现和 M4 构建产物，尚未通过阶段验收。见[审查报告](../reviews/2026-12-17-flash-review.md)和[Flash 修复计划，首卡 FB01](flash-fix/README.md)。

v0.6 制定时的基线：M0 独立建库通过（Windows x64 Debug，见 §7），M1～M4 尚未启动。[项目 README](../../README.md) 是使用入口；本文规定目标和验收边界，[原执行计划](execution/README.md) 给出类、函数、任务依赖与测试。细分计划不是新增授权。

本版在 v0.5 的双层 API 上固定内部接口。四个方向共享按操作种类特化的模板，不维护四份相同的释放逻辑。异步元数据先暂存，解决“内核已写入、Asio 尚未派发就销毁”的问题。依赖仍只有 standalone Asio、C++20 和系统 API；下游接入与业务性能评估不在范围内。

按任务查阅：[对象与桥接](execution/01-object.md) · [批处理与同步](execution/02-batch.md) · [异步公共链](execution/03-async.md) · [epoll](execution/04-reactive.md) · [IOCP](execution/05-iocp.md) · [已连接与协程](execution/06-connected.md) · [组合算法](execution/07-algorithms.md) · [验收与交付](execution/08-acceptance.md)。**B01** 是从 M0 开始首次实现时的第一张卡。

方法论参考：[`Madokakaroto/rdma_on_asio`](https://github.com/Madokakaroto/rdma_on_asio)（`execution_context` Service 扩展、两层 `op` 生命周期、`small_sglist` 栈/SBO 缓冲、`asio::async_initiate` 发起、`asio::associator` 特征转发、单操作与对象级取消语义、`.hpp` + `impl/*.ipp` 分离编译组织）。

---

## 0. 目标、硬性约束、非承诺边界与范围

### 0.1 目标与双层 Asio 接口定位

在不修改 `third_party/asio` 源码、不包装替换既有 `asio::ip::udp::socket` 对象的前提下，基于 Asio 的 `execution_context::service` 扩展机制，为 Linux / Android（`epoll_reactor`）与 Windows（`IOCP`）提供与 Asio 原生 I/O 对象及算法库同构的两层批量数据报接口：

1. **第 1 层 — 视图成员原语层（`asio::mmsg::basic_mmsg_socket_view`，单轮 `*_some` 语义，单次完成 `1 <= k <= N` 条报文）**：
   - 非连接（每包独立 `Endpoint`）：`sendmmsg_to_some` / `async_sendmmsg_to_some`、`recvmmsg_from_some` / `async_recvmmsg_from_some`
   - 已连接（无每包地址）：`sendmmsg_some` / `async_sendmmsg_some`、`recvmmsg_some` / `async_recvmmsg_some`
2. **第 2 层 — 组合算法自由函数层（`namespace asio`，对标 `<asio/write.hpp>` / `<asio/read.hpp>`，按报文条数循环推进剩余切片直至满足 `CompletionCondition`，默认 `asio::transfer_all()`）**：
   - 非连接：`asio::sendmmsg_to` / `asio::async_sendmmsg_to`、`asio::recvmmsg_from` / `asio::async_recvmmsg_from`
   - 已连接：`asio::sendmmsg` / `asio::async_sendmmsg`、`asio::recvmmsg` / `asio::async_recvmmsg`
   - 同时通过 `using` 导出至 `namespace asio::mmsg`，使 `asio::async_sendmmsg_to(view, ...)`、`asio::mmsg::async_sendmmsg_to(view, ...)` 与非限定 ADL 调用全部等价可用。

### 0.2 六条硬性架构约束

1. **`io_context` Service 扩展**：继承 `asio::detail::execution_context_service_base<Service>` 并由 `asio::use_service<Service>(ctx)` 管理生命周期；严禁自建后台线程或平行事件循环。
2. **直接复用既有 `udp::socket` 内部实现数据**：不复制/接管系统资源，不定义替代 `udp::socket` 的拥有型 socket 类；通过标准 C++ 派生探针成员指针复用 `basic_socket::impl_` 及其 `implementation_type`（`socket_`、`state_`、Linux/Android `reactor_data_`、Windows `cancel_token_`）。`safe_cancellation_thread_id_` 仅在 `ASIO_ENABLE_CANCELIO` 下存在，由原生 `start_*_op` 内部调用 `update_cancellation_thread_id`，扩展不直接读写。
3. **视图预绑定消除热路径 `use_service` 锁**：
   - 原语层与组合算法层的首参均为非拥有轻量视图 `basic_mmsg_socket_view<Protocol, Executor>`（不暴露接收裸 `udp::socket&` 隐式调 `use_service` 的入口）；
   - `view` 从 `udp::socket&` 构造时一次性完成 `use_service` 注册并缓存 `Service*` 与 `implementation_type*`。
4. **标准两层异步 `op` 类 + 现代 Asio 协程兼容**：
   - 底层原语实现独立的 `op` 类层次（`ASIO_DEFINE_HANDLER_PTR`、`handler_work` / `immediate_handler_work`、`binder2` 局部搬移后先 `p.reset()` 释放 `op` 再在 `fenced_block` 下回调）；
   - 组合算法层使用 `asio::detail::base_from_cancellation_state<Handler>`、`base_from_completion_cond<CompletionCondition>`、`asio_handler_is_continuation` 与 `asio::associator` 全特征转发；
   - 兼容无参默认 token（`asio::deferred`）、`asio::use_awaitable`、`use_awaitable_t::as_default_on`、`as_tuple`、`redirect_error`、`cancel_after`、`awaitable_operators`（`||` / `&&`）、自定义关联 Allocator 与 `associated_immediate_executor`。
5. **最大化复用底层 `SocketService`，且 Windows 严禁 Reactor**：
   - **Linux / Android**：复用 `reactive_socket_service<Protocol>` 基类的 `do_start_op`、`reactor_op_cancellation` 与 `impl.reactor_data_`；
   - **Windows**：**编译期强制要求 `ASIO_HAS_IOCP`；明确不支持、不实例化、不触碰 Windows `select_reactor`**；直接复用 `win_iocp_socket_service<Protocol>` 基类的 `native_non_blocking`、`start_send_op`、`start_send_to_op`、`start_receive_op`、`start_receive_from_op`、`iocp_op_cancellation` 与 `update_cancellation_thread_id`。
6. **与 `rdma_on_asio` 同构的独立扩展代码规范**：
   - 扩展头文件仅依赖 standalone Asio、C++20 标准库与系统 socket 头，不引入业务类型或 RDMA 后端；
   - 采用 `.hpp` 声明 + `impl/*.ipp` 分离，同时支持 `ASIO_HEADER_ONLY` 与 `ASIO_SEPARATE_COMPILATION`（提供 `mmsg/impl/src.hpp`）；
   - 源码注释严格使用纯 ASCII（规避 CP936 MSVC C4819），文件统一使用 LF 换行。

### 0.3 明确不做什么

- 不修改 `third_party/asio` 下任何文件。
- 不定义业务封包、流控、调度及重传策略，不接管应用的 socket 或事件循环。
- 不引入 Windows RIO 或 `USO`。
- 不依赖上级工程的 CMake 配置、测试框架或相邻仓库检出路径，不复制或维护 Asio 私有补丁。

### 0.4 库契约承诺 vs 待测系统假设（边界澄清）

为防止把操作系统内部优化或特定负载形态误写为库级不变量，明确区分以下边界：

1. **完成轮数与唤醒次数**：
   - 在正常事件派发（`owner != nullptr`）下，单次异步 `*_some` 原语严格对应 **1 次** 异步发起与 **1 次** 完成回调（返回 `1 <= k <= N` 条报文；若 `io_context` 未排空直接析构触发 `destroy()` / `owner == nullptr`，则仅释放资源而不触发用户回调）；
   - 组合算法在部分完成且条件允许时继续下一轮（最坏每轮推进 1 包），在满足条件、耗尽切片或出错/取消时正常完成 **1 次**。默认 immediate 路径不在发起栈内调用用户；显式绑定 immediate executor 时遵循其 dispatch 语义，可内联。
2. **Windows 内核成本边界**：
   - Linux / Android 在单轮 `*_some` 内通过单次 `::sendmmsg` / `::recvmmsg` 提交多包；Windows 后端在发起阶段仍通过非重叠循环逐包调用 Winsock（`::WSASend*` / `::WSARecv*`，`lpOverlapped = nullptr`），仅将多包合并进同一轮 Asio 操作与单次完成派发，**不承诺与 Linux 具有相同的内核系统调用成本**；
   - Windows 内核是否命中 `afd.sys` Fast-I/O、是否零内核 IRP 属于操作系统内部行为（待测假设），不是库契约；测试断言 `!asio::has_service<asio::detail::select_reactor>(io_ctx)` **仅证明未注册 Asio `select_reactor` 服务**，既不证明内核 Fast-I/O，也不排除系统或定时器自身的线程。
3. **零堆分配的精确成立条件与超限回退**：
   - 批量临时数组的内联条件：`step_count <= 32` 且所有报文展开后的 `total_segments <= 64`。异步结果暂存也内联 32 项；`op` 自身仍由 Asio 的 handler allocator 分配。分别验证这两类分配；仅统计 handler allocator 不能证明普通 `new[]` 未发生，也不保证任意 executor、token 或首次运行零分配；
   - 当 `step_count > 32` 或 `total_segments > 64`（如 `32 × 3 = 96` 段）时，`small_mmsg_list` **必须显式回退至临时堆数组**以完整承载全部报文的所有分段，**严禁静默丢弃或截断任何报文的尾部分段**；若单个报文自身的分段数超过系统单包上限（POSIX `IOV_MAX`），首包（`k == 0`）超限立即返回 `(asio::error::invalid_argument, 0)`，若本轮已完成前 `k >= 1` 包则按统一部分完成规则先返回 `({}, k)`，将该超限描述符留到作为下一轮首项时再报 `(asio::error::invalid_argument, 0)`。
4. **UDP 发送完成语义**：
   - 无论 `*_some` 还是组合算法 `asio::[async_]sendmmsg*`，“发送完成”仅保证报文已被**本机内核 socket 发送路径接受**，不保证对端收到。

---

## 1. 目录结构、实例化目标与模块挂载

### 1.1 目录与文件规划

下图为目标布局。`mmsg::mmsg` 是 CMake 消费入口，`<mmsg/mmsg.hpp>` 是公共伞头。默认采用子模块 `third_party/asio` 的 1.38.2（`8806a6803cde7054c3049d3666d3ec36786568c5`）。依赖 `asio::detail`，不能据相同的公开 API 推断任意版本兼容。父项目可用 `MMSG_ASIO_INCLUDE_DIR` 选择同一份 Asio 头，统一编译宏；替换版本须重过桥接编译与后端回归。

```text
mmsg_on_asio/
├── CMakeLists.txt                                # C++20 INTERFACE 目标；子目录消费不引入本库测试
├── CMakePresets.json
├── third_party/asio/                             # 上游 gitlink，不改源码
├── tests/
│   ├── CMakeLists.txt                            # 本仓库 CTest
│   ├── descriptor_smoke.cpp                      # M0：原生 UDP 与描述符互操作
│   └── mmsg_instantiations.cpp                    # M4：显式实例化原语与组合算法
└── include/mmsg/
    ├── mmsg.hpp                                  # 统一对外伞头文件
    ├── mmsg_types.hpp                            # 四类消息描述符、借用范围概念与截断常量
    ├── mmsg_socket_view.hpp                      # basic_mmsg_socket_view<Protocol, Executor> (*_some 原语层)
    ├── sendmmsg.hpp                              # namespace asio 组合发送算法声明
    ├── recvmmsg.hpp                              # namespace asio 组合接收算法声明
    ├── impl/
    │   ├── mmsg_socket_view.ipp                  # view 成员模板与 initiate_some
    │   ├── sendmmsg.hpp                          # 组合发送入口
    │   ├── recvmmsg.hpp                          # 组合接收入口
    │   └── src.hpp                               # ASIO_SEPARATE_COMPILATION 聚合编译单元入口
    └── detail/
        ├── config.hpp                            # 平台、IOCP 及取消能力门禁
        ├── message_traits.hpp                    # kind、描述符匹配与借用切片
        ├── socket_service_bridge.hpp             # ISO C++ [class.protected] 成员指针桥接器
        ├── small_mmsg_list.hpp                   # 栈/SBO 临时系统调用数组（InlineBatch=32, InlineIov=64）
        ├── batch_result.hpp                      # 元数据暂存，正常完成才提交
        ├── mmsg_ops.hpp                          # 构造原生批次、非阻塞尝试、同步重试
        ├── completion.hpp                        # 两后端共用的 handler 释放/完成顺序
        ├── composed.hpp                          # 组合推进、状态机与 associator
        ├── impl/
        │   └── mmsg_ops.ipp                      # POSIX ::sendmmsg/::recvmmsg 与 Windows 非重叠循环实现
        ├── reactive/
        │   ├── reactive_mmsg_op.hpp              # reactive_mmsg_op_base<K,M> + reactive_mmsg_op<K,M,Handler,E>
        │   ├── reactive_mmsg_service.hpp         # reactive_mmsg_service<Protocol>
        │   └── impl/
        │       └── reactive_mmsg_service.ipp
        └── win_iocp/
            ├── win_iocp_mmsg_op.hpp              # win_iocp_mmsg_op<K,M,Handler,E>，ready 或 slot0
            ├── win_iocp_mmsg_service.hpp         # win_iocp_mmsg_service<Protocol>
            └── impl/
                └── win_iocp_mmsg_service.ipp
```

### 1.2 平台后端编译期宏路由（`detail/config.hpp`）

```cpp
#if defined(ASIO_WINDOWS_RUNTIME)
#  error "asio::mmsg does not support Windows Runtime sockets."
#elif defined(_WIN32) || defined(__CYGWIN__)
#  if !defined(ASIO_HAS_IOCP)
#    error "asio::mmsg on Windows requires ASIO_HAS_IOCP; reactor mode is unsupported on Windows."
#  endif
#  if !defined(_WIN32_WINNT) || _WIN32_WINNT < 0x0600
#    error "asio::mmsg requires CancelIoEx for per-operation cancellation."
#  endif
#  define ASIO_MMSG_BACKEND_IOCP 1
#elif defined(__linux__) || defined(__ANDROID__)
#  if !defined(ASIO_HAS_EPOLL) || defined(ASIO_HAS_IO_URING_AS_DEFAULT)
#    error "asio::mmsg on Linux and Android requires the epoll reactor."
#  endif
#  define ASIO_MMSG_BACKEND_REACTIVE 1
#else
#  error "Unsupported platform for asio::mmsg."
#endif
```

---

## 2. 公共 API、输入标志、生命周期与组合算法契约

### 2.1 报文描述符、截断输出标志与输入 `flags` 契约（`mmsg_types.hpp`）

```cpp
namespace asio::mmsg {

inline constexpr std::size_t max_batch_size = 1024;  // 对齐 Linux UIO_MAXIOV 单轮上限

template <typename ConstBufferSequence = asio::const_buffer>
struct send_message {
  ConstBufferSequence buffers{};
  std::size_t bytes_transferred = 0;  // 输出：本包成功提交字节数
};

template <typename Endpoint, typename ConstBufferSequence = asio::const_buffer>
struct send_to_message {
  ConstBufferSequence buffers{};
  Endpoint destination{};
  std::size_t bytes_transferred = 0;  // 输出：本包成功提交字节数
};

template <typename MutableBufferSequence = asio::mutable_buffer>
struct recv_message {
  MutableBufferSequence buffers{};
  std::size_t bytes_transferred = 0;                 // 输出：本包实际拷入缓冲区的字节数（<= 槽容量）
  asio::socket_base::message_flags flags = 0;        // 输出：本包输出标志（仅含截断标记等输出位）
};

template <typename Endpoint, typename MutableBufferSequence = asio::mutable_buffer>
struct recv_from_message {
  MutableBufferSequence buffers{};
  Endpoint source{};                                 // 输出：发送方对端地址
  std::size_t bytes_transferred = 0;                 // 输出：本包实际拷入缓冲区的字节数（<= 槽容量）
  asio::socket_base::message_flags flags = 0;        // 输出：本包输出标志
};

inline constexpr asio::socket_base::message_flags message_truncated =
#if defined(ASIO_MMSG_BACKEND_IOCP)
    static_cast<asio::socket_base::message_flags>(MSG_PARTIAL);
#else
    static_cast<asio::socket_base::message_flags>(MSG_TRUNC);
#endif

template <typename R>
concept mutable_message_range =
    std::ranges::contiguous_range<R> &&
    std::ranges::sized_range<R> &&
    std::ranges::borrowed_range<R> &&
    (!std::is_const_v<std::remove_reference_t<std::ranges::range_reference_t<R>>>);

} // namespace asio::mmsg
```

**v1 输入 `flags` 严格白名单契约**：
- 诸如 `MSG_PEEK`（会把同一队首包重复读入多个槽位）、Linux UDP `MSG_MORE`（会把多次发送拼成一个报文）、输入 `MSG_TRUNC`（会使 Linux `recvmmsg` 返回未拷贝的线长而非实际拷入字节数）、`MSG_WAITFORONE` / `MSG_OOB` 均会破坏批量独立计数或长度契约；
- 因此 **v1 所有发送与接收接口仅接受输入 `flags == 0`**：任何非 0 输入 `flags` 在发起时（不进入内核调用）直接同步返回或异步 immediate 完成 `(asio::error::invalid_argument, 0)`；
- 接收侧每包输出字段 `msgs[i].flags` 在被写入前先清零，若该包发生截断则置位 `asio::mmsg::message_truncated`，且 `msgs[i].bytes_transferred` 严格等于实际拷入槽位缓冲区的字节数。

### 2.2 第 1 层：`basic_mmsg_socket_view` 单轮原语层（`mmsg_socket_view.hpp`）

- 内部持有 `(impl_type* impl_, service_type* service_, Executor executor_)`，提供 `rebind_executor<Executor1>` 与跨 `Executor1` 转换构造函数（支持 `use_awaitable_t::as_default_on`、`as_tuple_t::as_default_on`、`deferred_t::as_default_on`）。
- 提供 4 组同步 `*_some`（`sendmmsg_some`、`sendmmsg_to_some`、`recvmmsg_some`、`recvmmsg_from_some`，各含无 `flags` / 带 `flags` × 抛异常 / `error_code&` 重载）与 4 组异步 `async_*_some`（各含无 `flags` / 带 `flags` 重载，进入 `asio::async_initiate` 前统一将 `MsgRange&&` 归一化为 `std::span<Msg>` 按值传递，`initiate_*` 按值捕获 `(service_, impl_, executor_)`）。
- **同步 `*_some` 非阻塞优先契约**：
  - 无论 `socket.non_blocking()` 为何，同步 `*_some` **首先执行非阻塞批量尝试**（Linux/Android 传 `MSG_DONTWAIT`；Windows 确保 `internal_non_blocking` 后走 `lpOverlapped = nullptr` 循环）；
  - **只要本轮已完成 `k >= 1` 个报文，立即返回 `k`，绝不等待第 `k + 1` 个报文**（例如向绑定了 32 个非空接收槽的阻塞 socket 仅投喂 1 个报文，同步 `recvmmsg_from_some` 必须立即返回 `1`）；
  - 仅当 `k == 0 && ec == would_block` 时：若 `socket.non_blocking() == true` 返回 `(would_block, 0)`；若 `socket.non_blocking() == false`（默认阻塞模式），调用 `socket_ops::poll_read` / `poll_write` 等待就绪后重试。

### 2.3 第 2 层：`namespace asio` 组合算法层（`sendmmsg.hpp` / `recvmmsg.hpp`）

定义于 `namespace asio { ASIO_INLINE_NAMESPACE_BEGIN ... ASIO_INLINE_NAMESPACE_END }` 并 `using` 导出至 `namespace asio::mmsg`：

1. **计量单位与单轮步长截断规则（消除越界切片）**：
   - 组合算法的 `CompletionCondition` 签名 `std::size_t(const asio::error_code& ec, std::size_t messages_transferred_so_far)` **严格以“报文条数（datagrams）”而非字节数为计量单位**（完全兼容 `asio::transfer_all()`、`asio::transfer_at_least(k)`、`asio::transfer_exactly(k)`）；
   - 因为 `transfer_all()` 与 `transfer_at_least(k)` 在未完成时返回默认上限 `65536`（可能远大于 `remaining.size()`），同步与异步组合循环**必须统一按三者最小值截断下一轮切片长度**：
     ```cpp
     const std::size_t cond_limit = asio::detail::adapt_completion_condition_result(
         completion_condition(ec, total_transferred));
     const std::size_t step_count =
         std::min({cond_limit, remaining.size(), asio::mmsg::max_batch_size});
     if (step_count == 0) {
       break;  // 空批次、已完成全部剩余报文或完成条件返回 0 上限时，绝不发起底层 I/O
     }
     auto step_msgs = remaining.first(step_count);
     ```
2. **生命周期与借用起点契约（含 `asio::deferred` 语义，对齐 `asio::async_write`）**：
   - **地址稳定起点（创建即借用）**：由于 `async_*` 在**被调用创建异步操作（含返回 `asio::deferred` 惰性操作对象）的当刻**即捕获底层 `socket` 实现指针（`impl_`）并将描述符序列归一化为 `std::span<Msg>`，若调用方后续要启动该操作，**自调用 `async_*` 创建该操作起直至最终完成回调执行前**：
     1. 底层 `socket` 对象必须保持存活、不得关闭后立即在同一对象上重开（`close + reopen`）、不得移交（move）或跨上下文重绑（仅临时的 `basic_mmsg_socket_view` 壳本身可在 `async_*` 返回后立即析构）；
     2. 描述符序列的底层连续存储地址（`msgs.data()[0..N)`）严禁失效、扩容重分配或搬移（例如禁止“先拿到 `deferred` 操作 → 对 `std::vector` 扩容 → 再 `co_await`”）；
     3. 各描述符元素指向的 payload 缓冲区与 `Endpoint` 存储必须在操作实际启动至最终完成期间保持有效。
   - **防御性关闭检测**：发起第 `r + 1` 轮前若检测到 `!socket_svc_.is_open(impl)`（Windows 端额外校验首轮快照的 `weak_cancel_token_type` 是否 `expired()`，无 ABA 风险），立即以 `(asio::error::operation_aborted, total_transferred)` 终止续轮。

### 2.4 完成结果边界契约表（`*_some` 原语层）

| 场景 | 原语层返回 / 完成结果 `(ec, messages_transferred)` | Descriptor 状态保证 |
|---|---|---|
| 非零输入 `flags != 0` | `(asio::error::invalid_argument, 0)`（零 syscall） | 无修改 |
| 空批次 `msgs.empty()` | `({}, 0)`（默认异步非重入，零 socket I/O） | 无修改 |
| Socket 未打开 `!socket.is_open()` | `(asio::error::bad_descriptor, 0)` | 无修改 |
| 单批超上限 `msgs.size() > 1024` | 单轮自动截断尝试上限为 `1024`（组合算法层分多轮传完） | 单轮仅触碰前 `k <= 1024` 项 |
| 单报文分段数 `> IOV_MAX` | 首包超限返回 `(asio::error::invalid_argument, 0)`；第 `k >= 1` 包超限返回 `({}, k)` | 已完成包保留，超限包不发 |
| 0 字节 UDP 负载（`msgs[i].buffers` 总长为 0） | 合法发送/接收 1 个 0 字节 UDP 报文 | `msgs[i].bytes_transferred = 0`，计入条数 |
| 部分完成 `1 <= k < N` | `({}, k)` 单轮成功完成 | `msgs[0..k-1]` 回填真实结果；`msgs[k..N-1]` 未触碰 |
| 首包阻塞 `k == 0 && would_block` | 异步挂起等待就绪；同步按 `socket.non_blocking()` 返回 `would_block` 或 `poll` 重试 | 等待期间保持挂起 |
| 接收报文超槽容量（截断） | 不报错，计入成功接收条数，`bytes_transferred == 槽容量` | `msgs[i].flags == asio::mmsg::message_truncated` |

---

## 3. 双后端核心机制修正细则

### 3.1 `detail/socket_service_bridge.hpp` 与 `detail/small_mmsg_list.hpp`

- `socket_service_bridge.hpp` 通过标准 C++ 派生探针成员指针暴露 `basic_socket::impl_`、`reactive_socket_service_base` 的 `do_start_op` / `reactor_op_cancellation`、以及 `win_iocp_socket_service_base` 的四个 `start_*_op` / `iocp_op_cancellation`（零 `reinterpret_cast`，完全不暴露 Windows `get_reactor` / `start_reactor_op`）。
- `small_mmsg_list.hpp` 提供 `InlineBatch = 32` 的报文头内联存储与 `InlineIov = 64` 的分段描述符内联存储；任一维度超出内联容量时自动分配临时 `std::unique_ptr<T[]>` 承载全部分段，系统调用返回即释放，不驻留在 `op` 对象内。

### 3.2 Linux / Android 后端（`detail/reactive/`）

- `reactive_mmsg_service<Protocol>` 构造时缓存 `reactive_socket_service<Protocol>&` 与 `reactor&` 并调 `reactor_.init_task()`。
- `reactive_mmsg_op_base` 继承 `reactor_op`：`do_perform` 以 `MSG_DONTWAIT` 调用 `::sendmmsg` / `::recvmmsg`（`timeout = nullptr`，`EINTR` 重试）；`ret > 0` 清 `ec_`、暂存前 `ret` 项（含 `MSG_TRUNC` 和来源地址）并返回 `done`，不能因少收几包就返回 `done_and_exhausted`；`EAGAIN/EWOULDBLOCK` 返回 `not_done`。正常完成或显式 immediate 派发时才提交元数据；`owner == nullptr` 只释放、不回填、不回调。

### 3.3 Windows IOCP 后端（`detail/win_iocp/`）—— 无尾部追加 I/O 安全模型

为彻底根除“Slot-0 内核完成后、IOCP worker 执行 `do_complete` 前，原 `socket` 已 `close()`/析构/重开，或被用户改回 `non_blocking(false)`，或 `do_complete` 不在用户 `strand` 内”导致的悬垂访问、串扰及 worker 阻塞风险，Windows 后端采用**仅在发起期做非重叠批处理、Slot-0 挂起完成后直接返回 `1`** 的最小安全模型：

1. **发起阶段（处于调用方同步上下文 / `strand` 内，`impl` 保证存活）**：
   - 按非零 flags、空批次、未打开的顺序预检，提前结果同样派发一次；
   - 若 `(impl.state_ & socket_ops::non_blocking) == 0`，调用 `socket_svc_.native_non_blocking(impl, true, ec)` 置位 `FIONBIO = 1`；
   - 执行非重叠循环 `i = 0 .. step_limit - 1`（`lpOverlapped = nullptr`）：
     - 接收路径在错误归一化前识别 `WSAEMSGSIZE`、`ERROR_MORE_DATA` 或成功时的 `MSG_PARTIAL`，将 `message_truncated`、槽容量和私有来源地址暂存，清除 `ec` 并计入成功包数。异步正常派发时才提交 `msgs[i]`；
     - **统一部分完成返回规则**：一旦已完成 `k >= 1` 包而第 `k` 槽遇到 `WSAEWOULDBLOCK`、分段超限或任何后续错误，**必须清除 `ec = {}` 并立即走 immediate completion 完成 `({}, k)`**。下一轮重试该槽，重新检查确定性的描述符错误，不保证网络瞬态错误会重现。仅当 `k == 0 && ec != would_block` 时以 `(ec, 0)` 立即完成。
2. **挂起阶段（`k == 0 && ec == would_block`：仅提交 Slot-0 原生 `OVERLAPPED`）**：
   - 发起时已分配的 `win_iocp_mmsg_op` 从批量尝试切到 Slot-0。**不保存 `&impl` 或 `SOCKET` 句柄**，只借用第一项，持有弱令牌、完成所需的标量、私有来源地址和长度、handler 与 work；结果数组缩至一项，WSABUF 只活到原生提交返回；
   - **单操作取消地址对齐**：
     ```cpp
     asio::detail::operation* iocp_op = p.p;
     if (cancel_slot.is_connected()) {
       iocp_op = &cancel_slot.template emplace<iocp_op_cancellation>(impl.socket_, iocp_op);
     }
     // 必须将 iocp_op（而非裸 p.p）传给 start_send*_op / start_receive*_op，
     // 使 CancelIoEx(sock_handle, this) 的 OVERLAPPED 地址与提交给内核的地址严格一致！
     ```
3. **完成阶段（`do_complete`）**：
   - **不访问 `impl`、不访问 `SOCKET`、不追加任何尾部 `WSARecv*`/`WSASend*` 调用**；
   - **`owner == nullptr` 停机销毁分支（强制守卫）**：Asio `win_iocp_operation::destroy()` 会以 `owner = nullptr, result_ec = {}, bytes_transferred = 0` 调用 `do_complete`。因此必须先通过 `ptr p` 与局部 `handler` 搬移释放 `op` 内存；**当 `owner == nullptr` 时直接返回，严禁回填 `msgs_[0]`、严禁将其误判为收到 0 字节包、严禁调用用户 handler**；
   - Slot-0 正常派发时，先识别原始 `ERROR_MORE_DATA` / `WSAEMSGSIZE`，再按方向调用 `complete_iocp_recvfrom`、`complete_iocp_recv` 或 `complete_iocp_send`。成功只提交第 0 项（截断用槽容量，否则用完成字节数；来源先在私有 Endpoint 上 resize），报告 `({}, 1)`；失败 `(ec, 0)`。预排队批处理的 ready 结果独立派发，不再按 Slot-0 解码；
   - 同批在挂起期间到达的后续突发报文留在内核接收缓冲中，由调用方紧接着在自身协程/`strand` 内发起的下一轮 `*_some` 在阶段 1 一次性安全排空。

---

## 4. 取消、关闭与并发契约

1. **单操作级取消（`associated_cancellation_slot`）分级契约**：
   - **`*_some` 原语层**：完整支持 **`terminal | partial | total`** 三档取消（Linux/Android 经 `reactor_op_cancellation` 按 key 摘队列；Windows 经 `iocp_op_cancellation` 对齐 `iocp_op` 地址调 `::CancelIoEx(handle, this)`）；
   - **组合算法层（`asio::async_sendmmsg*` / `asio::async_recvmmsg*`）**：与 Asio 原生 `asio::async_write` 保持严格一致，构造 `base_from_cancellation_state(handler, enable_partial_cancellation())`，**v1 仅承诺支持 `terminal | partial` 两档取消，不响应纯 `cancellation_type::total` 信号**（无论处于第 1 轮零进度挂起还是已完成若干轮等待下一轮）；触发 `terminal | partial` 时，已完成的 `total_transferred` 精确返回，不丢失进度，也不影响同一 socket 反方向的在途操作。
2. **对象级取消、关闭与 `io_context` 停机销毁（`socket.cancel()` / `socket.close()` / `owner == nullptr`）**：
   - 挂起中的原语操作在 `cancel()` / `close()` 下以 `asio::error::operation_aborted` 完成；若 Windows Slot-0 在 `close()` 前已由内核成功完成并入队 IOCP，该旧原语按既有 Asio IOCP 语义报告已完成的 `1` 包，且绝不触碰后续重开的 socket；
   - 当 `io_context` 未运行完直接析构触发 `abandon_operations` / `destroy()`（`owner == nullptr`）时，双后端只销毁 `op` 与 `handler`，不提交本轮描述符元数据、不执行用户回调。内核可能已经写过借用的 payload 或发出数据，不承诺回滚；已正常派发的轮次也不回滚。`io_context::stop()` 本身不等于销毁。
3. **并发契约**：
   - 同一 `socket` 实例非线程安全（共享访问须经 `strand` 串行化）；支持 **1 个在途发送方向操作 + 1 个在途接收方向操作全双工并发**；同方向不得并发挂起多个未完成操作。

---

## 5. 渐进式实施里程碑、验收反例与门禁

### Phase M0：独立构建与最小消费者

- 从本仓库空构建树完成 CMake 配置、编译和 CTest。消费端只链接 `mmsg::mmsg`，不手工添加 include 路径。验证伞头自足、可借用与不可借用描述符范围、初始结果字段、原生 Asio 单包 loopback 的内容、长度及对端地址。该测试不验证批量收发。
- 作为 `add_subdirectory` 子项目使用时，不改变外层工程的语言标准、测试选项或引入本库测试。M1 先验证固定版本的受保护成员访问和后端签名；若桥接不可行，停止并复审，不修改 Asio。

### Phase M1：底座 + 非连接 `to/from` 原语跨平台最小闭环
- **交付物**：复用 M0 的配置和类型，补齐 `socket_service_bridge.hpp`、`small_mmsg_list.hpp`、`mmsg_ops.{hpp,ipp}`、`udp_mmsg_view`、Linux `reactive` 与 Windows `win_iocp` 的 `[async_]sendmmsg_to_some` / `[async_]recvmmsg_from_some`。在本仓库 `tests/` 注册 CTest，首条闭环必须用扩展原语实际收发，不能用 M0 的原生单包测试代证。
- **必测正例与反例**：
  - **预排队与单包不阻塞反例**：向绑定了 32 个非空槽位的 socket 仅投喂 1 个非空报文，同步（默认阻塞模式 socket）与异步 `recvmmsg_from_some` 均立即返回且**同时满足 `!ec && count == 1`**（第 2 次内核尝试遇 `EAGAIN`/`WSAEWOULDBLOCK` 不污染已完成的 `ec`），绝不阻塞等待第 2 包；预投喂 16 包时单轮排空；
  - **空队列挂起唤醒与停机 abandon**：先挂起 `async_recvmmsg_from_some` 再异步发包，正常唤醒并校验 payload 与对端 `Endpoint`；另挂起 1 个未唤醒接收操作后直接析构 `io_context`（触发 `owner == nullptr`），验证不触发回调、不回填 `msgs[0]` 且零泄漏；
  - **截断双路径校验**：分别在“预排队快路径”与“空队列挂起接收路径”投喂超槽容量报文，验证槽内前缀字节、返回值 `== 1`、`bytes_transferred == 槽容量`、`flags == message_truncated` 及发送方地址；
  - **Windows 生命周期与阻塞模式反例**：
    1. 让旧 socket 的 Slot-0 先在内核收包成功，在 `io_ctx.poll()` 派发前执行 `socket.close()` + `socket.open()` + `bind()` 并向新 socket 注入数据，验证旧原语仅报告旧包的 `1`，绝不消费新 socket 数据；
    2. 在 Slot-0 挂起期间调用 `socket.non_blocking(false)` 清除底层 `FIONBIO` 后发 1 包唤醒，验证 `do_complete` 立即返回 `1` 而不卡死 worker；
    3. 全流程结束后断言 `!asio::has_service<asio::detail::select_reactor>(io_ctx)`；
  - **输入 `flags` 反例**：传入非零 `flags`（如 `MSG_PEEK`），同步与异步均立即返回 `(invalid_argument, 0)`。

### Phase M2：已连接原语、分段 SBO/回退与现代协程 Token 矩阵
- **交付物**：补齐已连接 `[async_]sendmmsg_some` / `[async_]recvmmsg_some`、0 字节 UDP 报文支持、`small_mmsg_list` 多段散列回退与完整协程 token 支持。
- **必测正例与反例**：
  - **多段散列超内联上限反例**：构造 `32` 个报文 × 每包 `3` 段（共 `96` 段 `> InlineIov=64`），验证完整收发全部 `32` 包的全部字节，不丢尾段；构造 `<= 32` 包单段批次配合自定义计数 handler allocator 断言稳态热路径零额外堆分配；
  - **协程生态矩阵**：逐一验证无参默认 `deferred`（含左值 `std::array` 不发生退化浅拷贝、临时 `view` 不悬垂）、`use_awaitable`、`as_default_on`（适配 `socket` 与适配 `view`）、`as_tuple`、`redirect_error`、`awaitable_operators` (`||`) 与 `associated_immediate_executor`。

### Phase M3：组合算法层、步长截断与分级取消契约
- **交付物**：`mmsg/sendmmsg.hpp`、`mmsg/recvmmsg.hpp`、`mmsg/impl/{sendmmsg,recvmmsg}.hpp`、`mmsg/detail/composed.hpp`、`mmsg/mmsg.hpp`、`mmsg/impl/src.hpp`。
- **必测正例与反例**：
  - **`CompletionCondition` 截断反例**：`12` 包默认 `transfer_all()`（条件返回 `65536` 不产生越界 `span::first`）、`1500` 包（`> 1024` 在受控每轮完整推进下按 `1024 + 476` 切分，真实 UDP loopback 下经**至少两轮** `>= 2` 完整传完，允许内核出现部分完成而多于两轮）、以及对 `12` 包数组传 `asio::transfer_exactly(1)`（严格只发/只收第 1 包，绝不触碰第 2 槽）；
  - **取消分级反例**：分别在“零进度首轮挂起”与“已完成 1 包等待第 2 轮”时发射纯 `cancellation_type::total`（验证组合算法均忽略并继续等待）与 `cancellation_type::partial`（验证立即中止并精确返回已完成条数 `0` 或 `1`），且全双工下取消读端不影响在途写端；
  - **组合操作轮间 `close` 中止验证**：第 1 轮部分完成后执行 `socket.close()`（Windows 同时覆盖 `close + reopen` 后旧 `weak_cancel_token` 过期），验证第 2 轮立即以 `(operation_aborted, 已完成数)` 结束，不丢失已完成进度。

### Phase M4：独立消费者、跨平台实例化与回归

1. `tests/mmsg_instantiations.cpp` 必须真实实例化四组原语及组合算法的同步/异步路径。分别构建 header-only 和 `ASIO_SEPARATE_COMPILATION` 多 TU 消费者；分离模式仅一个 TU 包含 Asio 和扩展的实现入口，另一个只用公共伞头。两种模式均链接并核对无重复或缺失符号。
2. Windows x64 IOCP、Linux AArch64 epoll 各自实际执行 M1～M3 的 CTest，含异常、取消、关闭及停机；Linux x64 不代签 AArch64。Android arm64-v8a 用 NDK 官方 CMake toolchain 独立交叉编译并链接上述模板消费者，记录 NDK、API level 和 ABI。未上设备则运行记 `NOT-RUN`，编译成功不等于运行通过。
3. 使用干净消费者仅通过 `add_subdirectory` 和 `target_link_libraries(... PRIVATE mmsg::mmsg)` 构建，不借其他工程 include 或预生成文件。确认默认子模块和显式同版 Asio 目录均可用，子项目不注册本库测试。
4. 新增或实改测试须经无继承上下文的独立只读复核，核实生产入口、有效断言、正反对照及变异覆盖；`BLOCK` 修复并复审通过后方可收口。
5. **最终产品验收补充（2026-12-21）**：按[新合同](flash-final.md#contract)冻结同一候选。两原生平台各跑 Debug、Release 全量及双配置消费者，另做 Debug 压力，Android 验编译、链接与符号。以本轮原始命令、退出码、CTest 详细日志和 JUnit、夹具诊断、产物及[17 类反例独立复审](flash-final.md#checks)判定。不以 Python 索引为门禁，不免除本轮产品或证据缺陷。
6. **首轮复审与追补（2026-12-21）**：[原生全量 422/422、压力 80/80、消费者、负例及 Android 编译链接结果保留](flash-final.md#first-review)，Android 运行 NOT-RUN。M1 补截断双路径、尾槽和错误快照（J03/I07、J02/J04），M2 补零长包与空批次（C05），M3 补首轮零条件和真实 12 槽限 1（G04、G05/G11），M4 补命令、退出码和串行交接（FA10-A）。[追补卡](flash-final.md#dispatch-r2)不改变原合同，不授权改生产或构建，旧结果不代替新候选复验。
7. **FINAL-R2 复审与 FINAL-R3 追补（2026-12-21）**：[候选 E](flash-final.md#r2-review) 原生全量 422/422、压力 80/80、消费者、负例、Android 编译链接和两个真机消费者通过，另七项真机功能用例 NOT-RUN。M2 [C05-FA3](execution/06-connected.md#c05-fa3) 分别核两条消息的发送长度写回；M1 [J02-FA3](execution/08-acceptance.md#j02-fa3) 区分每个尾槽的 flags 和来源。两卡与其余六张功能已过的卡按[共用规则](flash-final.md#r3-repair)补实值，不改生产或构建。M4 [FA10-B](flash-final.md#fa10-b) 要求逐条记录命令、退出码与原件；构建失败不得继续跑测或自行换候选。
8. **FINAL-R3 复审与 FINAL-R4 追补（2026-12-21）**：[R3 原件与结论](flash-final.md#r3-review)保留：全量 422/422、压力 80/80、消费者、负例、Android 编译链接通过，运行 NOT-RUN 仅指 Android。[J03-FA4](execution/08-acceptance.md#j03-fa4) 修 flags 与换源方向；[G11-FA4](execution/07-algorithms.md#g11-fa4) 修尾槽实查数，连同 C05、I07、G04 修二进制显示。只改[四文件五函数](flash-final.md#r4-repair)，不改生产、构建或产品判据。[FA10-C](flash-final.md#fa10-c) 从开工至交接逐条留证，禁止循环验收、合并 rc 和对照重打包。沿用第 5 条验收合同。
9. **FINAL-R4 独立复审（2026-12-22）**：[候选 F 的实测与证据](flash-final.md#r4-review)：Windows 两配置各 106/106、Linux 各 105/105，全量共 422/422，另有压力 80/80；消费者矩阵、四负例、Android 两份 ELF 和四对象通过。5 张诊断卡共 18 个配置位置已核，逗号分隔的逐字节显示符合原合同。初判仅退 [FA10-C](flash-final.md#fa10-c-handoff)。用户接受四项一次性例外后，独立复核者据同一候选和原始记录[终判 PASS](flash-final.md#r4-decision)，此后用户已另行明确授权 FX07（X09），并于 2026-12-22 完成文档收尾，详见[当前状态](#current-status-2026-12-22)。

---

## 6. 执行纪律

1. 建库后按 `M1 → M2 → M3 → M4` 逐步授权实施。每阶段先跑最小闭环，再扩展边界；缺失能力不得以逐包异步循环伪装原生批处理。
2. 使用根目录 CMake、CTest 与 [README](../../README.md) 的命令。测试用回环地址和动态端口，设明确超时；失败、空选、跳过和未执行单列。每次记录候选、Asio SHA、工具链、目标、构建模式、实际用例和结果。
3. 本库验收只证明对应平台上的接口语义和资源生命周期；不承诺业务吞吐提升、特定内核快路径或未验证的 Asio 版本。

---

## 7. M0 验收记录（2026-12-17）

**结论：PASS，仅限独立建库和原生 UDP 单包互操作。** 候选为新仓库 `main` 首次提交前的本地工作树，无可执行的旧版本 RED 基线。环境为 Windows x64、Visual Studio 2022、MSVC 19.44.35214、CMake 4.3.2、Debug。

- **依赖独立性**：项目有独立 Git 根。`third_party/asio` 的 gitlink 与工作树均为 `8806a6803cde7054c3049d3666d3ec36786568c5`（1.38.2），指向官方上游，无本地修改或外部 Git 对象库借用。顶层及消费者生成的 MSVC 工程均使用本库 `include/` 和子模块 `third_party/asio/include/`，不依赖宿主或参考项目的源码、构建树和测试工具。
- **顶层**：`cmake --preset default -G "Visual Studio 17 2022" -A x64` → `cmake --build --preset default` → `ctest --preset default`，`mmsg.descriptors.asio_loopback` **1/1 PASS**。
- **父工程**：配置[消费者工程](../../tests/consumer/CMakeLists.txt)，首次配置同样指定上述生成器和架构。`BUILD_TESTING=ON` 时仅注册 `consumer.loopback`，**1/1 PASS**；`OFF` 时配置隔离检查通过，不计为运行测试。父工程保持 C++17，消费目标通过 `mmsg::mmsg` 获得 C++20。两次运行复用同一测试源码，验证两种接入方式，不计为两套功能覆盖。日志：`build/{default,consumer}/Testing/Temporary/LastTest.log`。
- **独立测试完整性复核**：早期 `BLOCK` 指出的四类描述符结果初值、收包前默认来源端点和父工程关闭测试时的选项保持均已补验。重新构建后，独立只读复审复跑两组 CTest、核对 ON/OFF 配置，最终 **PASS**。变异映射为静态推演，未实际注入变异。现有借用和可写性断言未单独验证连续性、定长约束或截断常量，不代表 §2.1 全量验收。

**未验证范围**：Linux、Android、远端全新克隆及分离编译均为 `NOT-RUN`。当前测试使用原生 `udp::socket`，不证明批量原语、组合算法、取消行为或性能收益。M1 待另行授权。
