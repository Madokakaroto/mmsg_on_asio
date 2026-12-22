# 03 · 异步公共链：token、handler、op 和完成

[单卡规则与符号](README.md)。先 A（V 后）→ [R](04-reactive.md) 或 [I](05-iocp.md) → U。这个顺序先用可控 op 证明析构，再用真实 Service，最后接 public token；不能用测试 op 代替真实收发。

## A · 只实现一次的完成协议

文件 `detail/completion.hpp`。参考 `detail/handler_alloc_helpers.hpp`、`detail/handler_work.hpp`、`detail/bind_handler.hpp`、`detail/reactive_socket_recvfrom_op.hpp::do_complete/do_immediate`、`detail/win_iocp_socket_recvfrom_op.hpp::do_complete`。固定版 `ASIO_DEFINE_HANDLER_PTR` 宏引用的模板参数名字是 **Handler**。不要把本计划的 H 简写直接放进宏所在的类。

### op 必须提供的成员

两后端的最终 op 都提供 `handler_type=Handler`、`io_executor_type=E`、`ASIO_DEFINE_HANDLER_PTR(具体类名)`、`Handler handler_`、`A::handler_work<Handler,E> work_`。先从 `Handler&` 移动构造 `handler_`，再 `work_(handler_,io_ex)`；易失败的准备步骤放在移动 handler 前，或使用已接管所有权的 guard。以下是编译期接口，不另加虚基类：

```cpp
outcome resolve(const EC& native_ec, N native_bytes);
void commit(N count);
static void do_complete(void* owner, A::operation* base, const EC& ec, N bytes);
static void do_immediate(A::operation* base, bool continuation, const void* io_ex);
```

`resolve` 只解释本地或系统结果，不触碰用户描述符；`commit` 调用 `results_.commit(msgs_,count)`。两个静态函数只转换真实 op 基类指针并调用下面的 `finish_op`。`do_immediate` 是已选中的显式 immediate 派发，不用 `owner=nullptr` 模拟成功。不要手调 `op->destroy()` 后又走完成。

### 公共函数与所有权

- `uses_default_immediate_v<Handler,E>`：用 `requires` 探测 `asio::associated_immediate_executor<Handler,E>::asio_associated_immediate_executor_is_unspecialised` 是否存在，对齐 `reactive_socket_service_base::start_op` 两个重载。判断的是 immediate executor，不是普通关联 executor。
- `release_op<Op>(typename Op::ptr& p) noexcept -> Op*`：仅在后端/派发函数即将无条件接管时，保存 `p.p` 后清 `p.p`、`p.v`，返回裸 op；不要调用会析构的 `reset()`。在此之前异常由 guard 回收。把所有参数、取消对象和 continuation 预先求好，交付后不得读写 op，即使启动函数还未返回。原生启动点必须同原生实现确认无“尚未接管即抛出”的路径。
- `enum class delivery { abandon, normal, immediate };`。`finish_op<Op>(Op* o,delivery mode,const EC& ec,N bytes,const void* io_ex)` 只做以下一次性序列：
  1. 建立 `typename Op::ptr p{addressof(o->handler_),o,o}` 并搬出 `work_`。`abandon` 来自 `do_complete(owner==nullptr)`：**不调用 resolve、commit、不读 span、executor 指针或任何外部存储**。仍把 handler 搬入局部对象，重设 `p.h` 到该对象，`p.reset()` 后返回。不能仅 `delete o`。
  2. 否则 `r=o->resolve(ec,bytes)`；单轮仅 `!r.ec && r.count>0` 才 `o->commit(r.count)`。使用 `A::binder2<Handler,EC,N> b(o->handler_,r.ec,r.count)` 搬走 handler。设置 `p.h=addressof(b.handler_)`，再 `p.reset()`；此后所有数据只来自局部对象。
  3. `normal` 在 `A::fenced_block(half)` 内 `w.complete(b,b.handler_)`。`immediate` 从搬出的 work 构造 `A::immediate_handler_work<Handler,E>`，调用 `complete(b,b.handler_,io_ex)`。`io_ex` 必须指向在本次同步派发调用中仍有效的 E；不能指入刚释放的 op。按原生位置保留 handler tracking。不得在 Service 中直接 `handler(ec,n)`。
- `do_complete` 以 `owner ? normal : abandon` 进入；`do_immediate` 以 `immediate,{},0,io_ex` 进入。默认 immediate 在原生调度器入队，最终走 `normal` 或 `abandon`，**不是**直接 `do_immediate`。显式 immediate executor 可以内联；用户若绑定 strand，要保证发起及以后轮次符合串行化契约。已派发到用户 executor 的工作不再属于 `owner==nullptr` 的未派发 op。

### Service 发起模板（R/I 同用）

1. `preflight` 得到 limit/ec。先查询 `ASIO_VERSIONED_NAME(handler_cont_helpers)::is_continuation(handler)` 和 `asio::get_associated_cancellation_slot(handler)`，二者都在移动 handler 之前。`span` 只保留 `first(limit)`（0 合法）。
2. `typename Op::ptr p{A::addressof(handler),Op::ptr::allocate(handler),nullptr}; p.p=new(p.v) Op(...,handler,io_ex);` 构造成功后、移交前若 `slot.emplace` 等准备步骤抛出，调用 `release_op<Op>(p)->destroy()` 走 abandon 再原样抛出；catch 仅包围准备步骤，不能覆盖已移交后的用户回调。**不能**让 `p.h` 指向 op 内部再自动 reset，宏先析构 op 才读取 allocator。不能复制只可移动的 handler。
3. 预检提前结果也必须走同一派发协议，绝不进入 socket 系统调用。真实 op 只在 R/I 规定的位置安装取消；不要同时保留另一个自制取消 lambda。按原生 slot 使用约束，signal、socket 和 context 在可能发出取消时保持有效，发射与完成串行化，单 slot 不同时用于两个在途操作。
4. 投递即移交。不能既 `post` 又 `start_*`；原生队列已经持有 work 的路径不得手工 `work_started/work_finished`。`owner==nullptr` 是纯销毁而不是 `operation_aborted` 回调。

### 单卡验收

`tests/op_lifetime.cpp` 内的 `test_op<Handler,E>` 仅实现上述最小接口，继承真实 `A::operation`，用 `Op::ptr` 分配、placement new，计数器放在测试栈上。参考 RDMA `ops.cpp::allocate_op`，不将替身编入生产头。`recording_handler` 记录调用次数、参数、调用时存活的 op 数；外部计数 allocator 记录分配/释放次数。先检查滞留 work，再检查全部归零。

- [ ] `A01` 实现 immediate 分类和 `release_op` → 默认/`bind_immediate_executor` 分支不同；本卡用只含 `p/v` 和计数析构的测试 guard，移交后两字段为空、返回原指针。真实 op 销毁留到 A02。
- [ ] `A02` 实现 `finish_op` 的 abandon 分支 → 让测试 op 的 `resolve/commit` 一旦被调用就置失败；`destroy()` 后两者与用户回调均 0，捕获资源释放，分配与释放配平。
- [ ] `A03` 实现 normal → `complete(non_null,...)` 传入与暂存不同的数字，检查最终返回的是**条数**，回调观察 op 已销毁；错误、空成功均不 commit。
- [ ] `A04` 实现 immediate → 使用有效的外部 executor 地址、显式绑定另一 executor；验证调用位置、仅一次、释放先于回调，不能假设显式 dispatch 必须排队。进入当前后端的 R 或 I。

## U · 公开异步发起（前置当前后端 R 或 I）

只改 `mmsg_socket_view.hpp`、`impl/mmsg_socket_view.ipp`。参考 `basic_datagram_socket.hpp::initiate_async_receive_from`、`detail/non_const_lvalue.hpp`、`async_result.hpp` 与 `deferred.hpp`。重载矩阵在 [01](01-object.md)。`initiate_some<K,P,E>` 定义在扩展 detail 中，字段和构造顺序固定：

```cpp
using executor_type = E;
active_service<P>* service_;
native_impl<P>* impl_;
E executor_;
E get_executor() const noexcept;
template<class Handler, class M>
void operator()(Handler&& h, span<M> msgs, F flags) const;
```

- 值聚合初始化；`get_executor` 返回保存的 executor。`operator()` 用 `A::non_const_lvalue<Handler> h2(h)`，再 `service_->template async_some<K>(*impl_,msgs,flags,h2.value,executor_)`。不得对 handler 做第二次 `async_initiate`。异步发起器不保存 `view*`、`R&` 或 `Handler&`。
- `view.async_impl<K>(R&& r,F flags,Token&& token) const -> decltype(auto)` 必须先 `auto msgs=to_span<K,P>(std::forward<R>(r))`，再 `return asio::async_initiate<Token,Sig>(initiate_some<K,P,E>{service_,impl_,executor_},token,msgs,flags);`。这里按固定版传**命名的 token**；上层重载转发给此函数，保持 `async_initiate` 的精确返回类型。即使默认 token 是 deferred，也只复制 span 值，不把 `std::array` 作为 initiation 参数传递。
- 默认 `E` 未指定 token 时使用 Asio 自己的 `default_completion_token_t<E>`；适配后的 executor 可以改变默认值。不能把返回类型硬编码为 `void` 或 `awaitable<N>`，也不允许手动 resume。创建起保持 socket 和描述符地址稳定；启动至完成保持缓冲区、地址和序列有效，不允许并发访问其结果。

- [ ] `U01` 实现发起器 → 测 `get_executor` 和直接用 move-only handler 启动一次空批，发起栈不回调，驱动 context 后 `({},0)`。
- [ ] `U02` 实现 `async_impl` 和 `async_sendmmsg_to_some` 两重载 → 回环目标用原生收包，验证条数、每项长度、非法 flags 不发包且回调一次。
- [ ] `U03` 接 `async_recvmmsg_from_some` 两重载 → 预排队与挂起各收一次，回调中已能看到原数组的来源、长度、payload，验证临时 view 可销毁。
- [ ] `U04` 不改生产代码 → 普通回调、move-only handler、`bind_executor(strand,...)` 各验证一次成功和错误；检查回调实际在指定 strand 内。进入 [J 联合验收](08-acceptance.md)。
