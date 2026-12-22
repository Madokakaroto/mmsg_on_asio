# 02 · 单轮批处理与同步重试

[符号、依赖和单卡命令](README.md)。M1 顺序：D → 当前平台 P 或 W → S → [V](01-object.md)。本册不分配 handler，不做异步派发。四种 K 共享布局和算法；M1 只要求实例化 `send_to/recv_from`，M2 在同一实现中补 `send/recv`。

## D · 从描述符到连续的系统数组

前置 B。参考 `mmsg_types.hpp`、Asio 的 `buffer.hpp`（`buffer_sequence_begin/end`、`const_buffer`、`mutable_buffer`）、`ip/basic_endpoint.hpp`、`detail/socket_types.hpp`、`detail/socket_ops.hpp`。**不使用有截断上限的 `buffer_sequence_adapter` 代替完整展开**。

### D01–D03 · `detail/message_traits.hpp`

- `enum class kind { send_to, recv_from, send, recv };`。`is_receive_v<K>` 对 `recv_from/recv` 为真；`has_address_v<K>` 对 `send_to/recv_from` 为真。分支用 `if constexpr`，不访问不存在的成员。
- `message_traits<M>` 主模板不匹配；为 `send_to_message<EP,B>`、`recv_from_message<EP,B>`、`send_message<B>`、`recv_message<B>` 分别给出 `operation`、`endpoint_type`（无地址为 `void`）、`buffers_type=B`。发送要求 `asio::is_const_buffer_sequence<B>`，接收要求 `asio::is_mutable_buffer_sequence<B>`；有地址时 `EP` 必须是 `P::endpoint`。
- `message_range<K,P,R>`：先检查现有 `mutable_message_range<R>`，再检查实际元素非 volatile、traits 匹配 K 和 P、缓冲区方向正确。用 `requires` 让不支持的类型在重载选择时退出。不要对 R 先 decay；`const span<M>` 可写不等于 `span<const M>`。
- `to_span<K,P>(R&& r) -> span<M>`：M 为去引用后的元素类型，从 `ranges::data(r), ranges::size(r)` 构造，不复制元素。支持左值数组、vector 和临时可借用 span；拒绝临时拥有型容器。

### D04–D06 · `detail/batch_result.hpp` 与 `detail/small_mmsg_list.hpp`

```cpp
struct outcome { EC ec{}; N count{}; };          // 最终或本次尝试的报文数
struct plan_step { EC ec{}; N limit{}; };       // limit=0 时不得做 socket I/O
plan_step preflight(F flags, N size, bool open);
outcome finish_prefix(N done, EC first_error);
```

- `preflight` 顺序固定：非零 flags → `invalid_argument,0`；空 → `{},0`；未打开 → `bad_descriptor,0`；否则 `{},min(size,1024)`。`open` 用原生 `is_open(impl)`，不调用系统 API。只有 `limit>0` 才能 `first(limit)` 进入后端。
- `finish_prefix` 仅用于单轮：`done>0` 返回 `({},done)`，否则保留本次错误。不会把组合算法的 `(ec,total)` 清掉。`is_blocked(EC ec) -> bool` 统一识别 `would_block` 和 `try_again`。
- `small_array<T,Inline>`（定义在 `small_mmsg_list.hpp`，仅用于原生 POD 与结果值）：字段 `array<T,Inline> local_`、`unique_ptr<T[]> heap_`、`N size_`。禁复制、移动。`reset(N n)` 丢弃旧内容，`n>Inline` 精确分配 n 项，否则释放 heap；`data()`、`operator[](N)` 提供可写/只读访问，`size() const` 返回活动项数，`uses_heap() const` 检查 heap 非空。无逐项扩容；使用方显式初始化将读到的字段。
- `slot_result<K>`：发送只有 `N bytes`；接收另有 `F flags`，仅 `recv_from` 再有私有 `udp::endpoint source`。`batch_result<K>` 持有 `small_array<slot_result<K>,32> slots`，`reset(N n)` 分配并初始化活动元数据；`commit(span<M> msgs,N k) const` 只复制前 k 项的 `bytes_transferred`，按方向再赋 `flags/source`，不改 payload 指针、destination 或其余槽。零拷贝的是 payload，不是结果元数据。
- 暂存与系统数组分开：同步时结果在栈上，异步时结果在 op 内，**只有 commit 能修改调用方的结果字段**。大于 32 项可有独立的结果溢出分配。`small_mmsg_list.hpp` 不反向包含 `batch_result.hpp`。

### D07–D10 · `detail/small_mmsg_list.hpp` 与 `detail/mmsg_ops.hpp`

```cpp
struct slot_layout { N offset, segments, capacity; };
struct small_mmsg_list {
  small_array<slot_layout,32> layout;
  small_array<native_buffer,64> buffers;
  // epoll only: small_array<::mmsghdr,32> headers;
  void reset_slots(N n);
  void reset_buffers(N total);
  native_buffer* first(N i);
};
```

`native_buffer` = `::iovec` 或 `::WSABUF`。`reset_slots` 分配 layout 和平台所需 headers，`reset_buffers` 分配分段，`first(i)` 返回 `buffers.data()+layout[i].offset`。**POSIX 的 headers 必须是真正连续的 mmsghdr 数组**，不要在每个头后面夹入自定义字段。Windows 没有 mmsghdr，不定义仿制的系统 ABI。`mmsg_ops.hpp` 包含下列模板和辅助函数：

1. `segment_limit() -> N`：POSIX 取 `IOV_MAX`，未定义时用 `sysconf(_SC_IOV_MAX)` 的正值（缓存一次，失败返回 0，由 `measure` 拒绝），Windows 取 `DWORD` 可表示的最大数量，不套用 Asio adapter 的内部上限。`checked_add(N& total,N n) -> bool` 检查加法回绕，失败保持 total 不变；Windows 还检查每段 `ULONG` 长度和单报文 `DWORD` 总长度。
2. `measure<K>(const M& msg,N max_segments,slot_layout& slot) -> EC`：用 Asio 序列迭代器逐段计算数量和容量，不把 `size()` 当作所有序列的接口。超限/溢出 → `invalid_argument`。有实际分段时按原顺序保留，包括零长度段；完全空序列规范成一个零长度 native buffer，计入内联额度。零长使用有效的静态占位地址，不读取它。
3. `layout_prefix<K>(span<M> msgs,small_mmsg_list& list,N max_segments) -> plan_step`：先 `reset_slots`，依次 `measure` 并记录整数 offset；在首个非法描述符处停止。若首项非法则失败；否则只为有效前缀分配一次分段数组并返回该前缀长度。后项的错误不能覆盖前项尚未尝试的 `would_block`，也不能先假定有效前缀均已完成。
4. `fill_buffers<K>(const M& msg,native_buffer* dst)`：第二遍按同一规则填 `iov_base/iov_len` 或 `buf/len`；发送按系统 ABI 要求仅在原生边界去 const，接收必须原本可写。禁止在填完指针后扩容。调用方在借用期间不得改变序列，迭代/转换不得抛出或重入 socket。
5. `prepare_batch<K>(span<M> msgs,small_mmsg_list& list,batch_result<K>& out) -> plan_step`：调用 `layout_prefix`，为有效前缀 `out.reset(limit)`，再逐项 `fill_buffers`。内存不足在此边界转为 `asio::error::no_memory,0`，不得从 reactor 的 `perform` 漏出分配异常；handler op 自己的 allocator 分配失败仍按 Asio 发起期异常处理。在发生 socket I/O 前完成本轮所需数组分配。
6. `try_batch<K>(A::socket_type s,span<M> msgs,small_mmsg_list& list,batch_result<K>& out) -> outcome`：只接预检后非空切片；`prepare_batch` 后仅对有效前缀调用当前平台的 `try_native<K>`。它**不等待、不提交元数据、不启动异步**。list 由调用点持有，Windows 需要在返回阻塞时立刻复用其第 0 组 WSABUF。`try_batch` 不保存 list 引用。

第一遍记录 offset、第二遍填值是本库选择；不能把 RDMA 单条 SGE 构建器的扩容方式套到已保存多组指针的批次。`measure` 和 `layout_prefix` 的显式上限参数可测试，不加全局测试开关。

- [ ] `D01` 定义 kind 和四个 traits → 静态断言各自的操作、缓冲类型和地址类型；普通整数无匹配特化，方向约束的调用负例留给 D02。
- [ ] `D02` 加 `message_range` → 左值 array/vector、可写 span 通过；const 元素、临时 vector、deque、非描述符、错误 endpoint、只读接收缓冲不通过。
- [ ] `D03` 加 `to_span` → span 地址和长度等于原范围，写回反映到原数组；空范围不解引用。
- [ ] `D04` 实现两个返回值和预检/错误归并 → flags+空+未打开、空+未打开、未打开、1、1024、1025 逐个核对；`(1,would_block)` 清错，`(0,would_block)` 保留。
- [ ] `D05` 实现 `small_array` → 0、32、33、32 的 size、heap 标志，仅非空时写首尾，静态拒绝复制/移动。
- [ ] `D06` 实现 `slot_result/batch_result` → 只提交第一项时清旧 flags、写新地址，第二项三字段哨兵保持；销毁未提交结果不改任一项。
- [ ] `D07` 实现 `small_mmsg_list` 和 `checked_add` → 两个维度独立跨 32/64，`first(i)` 地址正确，溢出不回绕。
- [ ] `D08` 实现 `segment_limit/measure` → 3 段含空段、空序列、超测试上限、容量精确；上限为 0 时即使空序列规范化也返回 `invalid_argument`；不制造失效指针。
- [ ] `D09` 实现 `layout_prefix` → 以限制 2 输入 `[1,3,1]` 仅返回首项，`[3,1]` 返回 `invalid_argument,0`，不误报已完成。
- [ ] `D10` 实现 `fill_buffers/prepare_batch` → 32×3 段验证 96 个地址和长度，最后一段可读写；32×2 不溢出，33×1 只报文维度溢出。

## P · Linux/Android 单轮（M1，前置 D）

模板留在 `detail/mmsg_ops.hpp`；仅非模板系统调用用 `ASIO_DECL` 声明、`detail/impl/mmsg_ops.ipp` 定义。参考 `detail/impl/socket_ops.ipp::non_blocking_recvfrom` 的错误映射，不用逐包模拟 mmsg。核对 libc 确实提供两个符号；glibc 的 `_GNU_SOURCE` 在编译单元系统头之前生效，必要时由构建目标传递，不在公共头中间补宏。NDK 不提供目标 API 时停止报告，不改成逐包循环。

- `fill_header<K>(::mmsghdr& h,const M& msg,slot_layout slot,::iovec* first,slot_result<K>& out)`：整头清零，设 `msg_iov/msg_iovlen`；`send_to` 用 `destination.data()/size()`，`recv_from` 用 `out.source.data()/capacity()`；连接模式 `msg_name=nullptr,msg_namelen=0`。不复用旧的输出 flags。
- `posix_batch(A::socket_type s,bool receive,::mmsghdr* h,unsigned n) -> outcome`：`sendmmsg(s,h,n,MSG_DONTWAIT)` 或 `recvmmsg(s,h,n,MSG_DONTWAIT,nullptr)`。负数立即存 errno，`EINTR` 重试；阻塞返回 `would_block,0`，其余用 Asio system category；正数返回成功条数，不读残留 errno。非空请求异常零进度按 `would_block` 防止成功空转。
- `try_native<K>(s,span<M> prefix,small_mmsg_list&,batch_result<K>&) -> outcome`：填前缀各头，调用 `posix_batch`，只对前 k 项提取 `msg_len`、接收 `MSG_TRUNC`，`recv_from` 调私有 source 的 `resize(msg_namelen)`。无输入 `MSG_TRUNC`，长度是实际拷入字节。接入 `try_batch`。

- [ ] `P01` 填原生头 → 检查连续步距、分段、地址及地址长度；接收地址指向暂存，不是 `msgs[i].source`。
- [ ] `P02` 实现 `posix_batch` → 空读非阻塞、原生预排队两包一次读两包、非法 fd 精确报错。
- [ ] `P03` 接发送 `try_native/try_batch` → 两个 destination 分别收到正确数据，暂存长度正确，未 commit 前描述符不变。
- [ ] `P04` 接接收和截断 → 普通包和超长包同批，逐包核对 bytes、flags、来源及尾槽；实际构造超过 `segment_limit()` 的首项和后项，验证只发合法前缀。

## W · Windows 单轮（M1，前置 D）

同 P 的文件边界；参考 `detail/impl/socket_ops.ipp` 中 Winsock 分支。非重叠调用的 `lpOverlapped` 和完成例程均为空。使用局部 `DWORD bytes=0,flags=0`，失败时立即保存 `WSAGetLastError()`。

- `win_send(SOCKET s,WSABUF* b,DWORD n,const udp::endpoint* to,N& bytes) -> EC`：有地址 `WSASendTo`，否则 `WSASend`，标志 0。`win_recv(SOCKET s,WSABUF* b,DWORD n,udp::endpoint* from,N capacity,N& bytes,F& flags) -> EC`：有地址 `WSARecvFrom`，否则 `WSARecv`，私有地址的 `int len` 每次从 capacity 初始化，成功及截断时 resize。
- `decode_recv(int raw,DWORD native_flags,N reported,N capacity,N& bytes,F& flags) -> EC`：`raw` 是成功 0 或原始错误值。`WSAEMSGSIZE/ERROR_MORE_DATA` 或成功且 `MSG_PARTIAL` → 成功、长度等于容量、仅置 `message_truncated`；普通成功清 flags、取真实长度。不得把阻塞或其他错误当成截断。`win_error(int raw) -> EC` 统一映射 `WSAEWOULDBLOCK`、`ERROR_PORT_UNREACHABLE`，其余按原生对应路径和 system category。
- `try_native<K>` 与 P 同签名，按顺序逐项调用上述函数，地址只用 destination 或结果暂存。任一失败即 `finish_prefix(k,ec)`，不得在成功后再等待或提交重叠尾包；没有失败时返回完整前缀。接入 `try_batch`。临时网络错误不保证下次内核重放；非法描述符作为下一轮首项会再次校验。

- [ ] `W01` 实现错误及截断解码 → 正常、两种错误截断、成功带 PARTIAL、阻塞、无关错误；截断时故意传 reported=0 和非零容量。
- [ ] `W02` 实现非重叠 `win_send` → 两个端口的原生接收端验证目的地址及字节；不得自行设置重叠回调。
- [ ] `W03` 实现 `win_recv` → 在已设 native 非阻塞的 socket 上验证空读、普通包和短槽，来源写入私有端点。
- [ ] `W04` 接 `try_native/try_batch` → 实际批量收发，第二槽阻塞仍是 `({},1)`；另测 `finish_prefix(1,非阻塞以外错误)` 仍清错。

## S · 同步驱动（M1，前置 P 或 W）

只改 `detail/mmsg_ops.hpp`。`ensure_native(native_service<P>& svc,native_impl<P>& impl,EC& ec) -> void`：先清 ec，Windows 仅当 `(impl.state_ & SO::non_blocking)==0` 时调 `svc.native_non_blocking(impl,true,ec)`，Linux 不更改 fd 模式。`wait_ready<K>(A::socket_type s,SO::state_type state,EC& ec)` 调 `SO::poll_read/write(s,state,-1,ec)`，中断重试，其他错误返回。同步 `poll_*` 不等于创建 Asio `select_reactor`。

`sync_some<K>(native_service<P>& svc,native_impl<P>& impl,span<M> prefix,EC& ec) -> N`：确保模式；每次用局部 list 和结果调用 `try_batch`。有进度立即 `commit`、清错返回 k；零进度非阻塞错误以外的错误直接返回 0。只有 `would_block` 且**用户**未设置 `SO::user_set_non_blocking` 才等待重试，不能拿 `SO::non_blocking` 判断用户意图。临时系统数组不跨等待保存。

- [ ] `S01` 实现 `ensure_native` → 调用前后 socket 的用户 `non_blocking()` 不变；Windows 底层已可非阻塞尝试，重复调用可用。
- [ ] `S02` 实现 `wait_ready` → 预投喂可读、可写 socket 成功，非法句柄报 `bad_descriptor`；有超时保护。
- [ ] `S03` 实现 `sync_some` → 用真实 impl 测用户非阻塞空读、阻塞模式 1/32 提前返回、另一端延后发送唤醒；校验实际走到等待分支，线程只允许在测试夹具。进入 [V](01-object.md)。
  - <a id="s03-fx06"></a>**2026-12-18 · FX06 追补（待修，仅 `tests/sync_ops.cpp::run_s03` 及本 TU 测试夹具）**：`:181–189` 的 `sleep_for(50ms)` 无法排除发送先发生。线程中再调用 `receiver.local_endpoint()` 也没有必要。原两个对照保留；不改生产头，不用时间长短判定是否进入等待。
    1. **只观察真实尝试**：在测试命名空间 `s03_probe` 定义 `buf : asio::mutable_buffer`，携带外部 `trace*`；`msg` 用 `recv_from_message<udp::endpoint,std::array<buf,1>>`。只为该 `std::span<msg>` 定义 `template<kind K> outcome try_batch(socket_type, std::span<msg>, small_mmsg_list&, batch_result<K>&) noexcept`。`sync_some` 的未限定调用通过 ADL 找到它；内部必须用全限定 `asio::mmsg::detail::try_batch<K,msg>(...)` 调真实实现一次，记录并原样返回，不能伪造结果、替换 `wait_ready` 或改 Asio。正反编译探针已在 MinGW 和 NDK Clang 确认此分派，仍须在目标平台运行。
    2. **先空读再投包**：主线程预存目的端点，确认用户阻塞模式，使用独立槽存储。首次真实尝试返回 `would_block,0` 后才通过原子标记通知 feeder；线程有界等标记、只操作 sender、用 ec 版发送一次 `wak`，退出后 join。未看到标记就超时失败，保留 CTest 硬超时。观察器里只用预分配记录，不抛异常。
    - **验证与预期**：双端跑 S01–S03。要求首次确为阻塞错误且零条、后一次成功 1 条、内容/来源正确；预投对照首试即成功，非阻塞空读不重试。对照 `detail/mmsg_ops.hpp:451–467` 的实际控制流核实 `would_block` 且未置用户非阻塞时经过 `wait_ready` 才重试。分别报告实测尝试序列和源码推断；不能声称测到了内核阻塞时长。观测器没命中不得退回 sleep。
  - [ ] `S03-R2` <a id="s03-r2"></a>**P1 · 首试阻塞才发包，溢出也能安全报错** · 前置：[S53](../flash-fix/08-fx06-r2.md#s53) · 双端 · 仅 `tests/sync_ops.cpp::s03_probe`、`run_s03`。
    - **问题与证据**：`:127–135` 每次尝试无条件发布 marker；`:322–328` 两槽共用 storage；`:368–374` 先以 `attempts-1` 读数组再查 overflow，超过 8 次时诊断本身越界。`fb01` 旧日志 `:265–267` 的 1/1/2 不能证明这些路径安全。
    - **修法**：`trace::record` 只在第一次发布原子枚举 `pending → blocked/invalid`，仅完整 `(would_block,0)` 为 blocked；生产结果原样返回。feeder acquire 等待，有界、仅 blocked 发送一次，invalid 直接结束并报错；不能以第二次尝试修正首试。两槽用两块独立数组。区分尝试总数和已存数，超限只置 overflow；所有打印与断言先验证边界，无记录不索引，溢出标截断并失败。保留真实 ADL 转发、主线程预存 endpoint、join 和 CTest 硬超时。
    - **验证与预期**：自检 0 条记录、首试成功后才阻塞、`would_block,1`、连续 9 条记录；走同一诊断/判定函数，未越界、非法首试不放行、溢出拒绝。双端跑 S01–S03，`-V` 输出空非阻塞仅一次 `(would_block,0)`、预投仅一次 `(ok,1)`、阻塞场景先 `(would_block,0)` 再成功 1 条，实测次数至少 2，`wak` 3 字节且来源正确。`wait_ready` 的调用由源码确认，不把它写成测到的阻塞时长。
  - **[R2-53](../flash-fix/09-fx06-r3.md#r2-53) · S03-R2 PASS**：`W:141–172`、`L:141–172` 三组实测 1/1/2 次，等待组先 `(would_block,0)` 后 `(ok,1)`。已核对真实 ADL 转发、独立存储、首试门槛与 9 条记录溢出自检。只回归。
