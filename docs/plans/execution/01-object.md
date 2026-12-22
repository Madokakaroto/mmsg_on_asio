# 01 · 从已有 socket 到 view 和 Service

[执行规则、符号和运行命令](README.md)。**先 B，做完 [02 的 S 组](02-batch.md)才回到 V。** 只扩展 `basic_datagram_socket<ip::udp,E>`，不接受裸句柄、TCP、临时 socket 或 `const socket&`。

## B · 原生桥接（M1，前置 M0）

改 `detail/socket_service_bridge.hpp`；仅 B02 可改 `detail/config.hpp`。参考 `basic_socket.hpp` 的 protected `impl_`、`detail/io_object_impl.hpp` 的三个 getter、`detail/{reactive,win_iocp}_socket_service{,_base}.hpp`。桥接只暴露以下内容：

```cpp
template<class P, class E>
struct socket_probe : asio::basic_socket<P,E> {
  static decltype(auto) object(asio::basic_datagram_socket<P,E>& s) noexcept {
    constexpr auto pm = &socket_probe::impl_;
    return (s.*pm);
  }
};
```

- `socket_probe` 不实例化。用派生类名形成 protected 成员指针，作用于真实基类子对象；返回表达式带括号，测试必须证明是左值引用。不得向下转型、取偏移、改访问宏或重建 `io_object_impl`。
- `native_service<P>` = `A::reactive_socket_service<P>` 或 `A::win_iocp_socket_service<P>`；`native_impl<P>` = `typename native_service<P>::implementation_type`。后者来自原生 Service，**不含 E**，不可把外层 `io_object_impl` 当成它。
- `native_start_access` 仅派生自当前平台的原生 `*_socket_service_base`，不构造实例。以 `static constexpr auto start = &native_start_access::do_start_op;` 形式取得基类成员指针；实际调用用 `(socket_svc_.*native_start_access::start)(impl, ...)`。不要将成员指针转成派生类成员指针。
- epoll 暴露 `start` 和 `using cancellation = ...::reactor_op_cancellation`；IOCP 同样暴露 `send`、`send_to`、`recv`、`recv_from` 分别指向 `start_send_op`、`start_send_to_op`、`start_receive_op`、`start_receive_from_op`，`cancellation` 为 `iocp_op_cancellation`。不暴露 `get_reactor`。签名和参数顺序分别见 [R](04-reactive.md) 和 [I](05-iocp.md)。
- Windows 在包含 `asio/detail/config.hpp` **之后**检查 `ASIO_HAS_IOCP` 和 `_WIN32_WINNT >= 0x0600`。固定 Asio 在未指定时通常设为 `0x0601`，不改用户编译宏。更低目标下 `iocp_op_cancellation::operator()` 没有 `CancelIoEx` 实现，不能宣称支持三档取消。`safe_cancellation_thread_id_` 是条件字段，不读取。Linux/Android 必须有 epoll 且非默认 io_uring。

**首卡 B01 的允许文件只有桥接头、`tests/socket_bridge.cpp`、`tests/CMakeLists.txt`。** 在 `io_context` 上开两个回环 UDP socket。取 `auto& obj = socket_probe<P,E>::object(s)`，`auto& impl = obj.get_implementation()`；Windows `native_handle()` 是可转换的包装类型，比较时转换为 `A::socket_type`。禁止用独立创建的 socket 代替对象身份检查。B03/B04 只编译核对成员指针和取消类型，不用假 op 调用真实内核。

B03/B04 的 `is_invocable_r_v` 参数固定为 `void, decltype(成员指针), native_service<P>&, native_impl<P>&, ...`，省略号按以下列表展开。另断言 `invoke_result_t` 恰为 void。用原生头定义的类型，不要复制 Asio 内部类。

- epoll `start`：`int, A::reactor_op*, bool, bool, bool, bool, void(*)(A::operation*,bool,const void*), const void*`；取消对象用 `A::reactor*, A::reactor::per_descriptor_data*, A::socket_type, int` 构造。
- IOCP `recv_from`：`WSABUF*, N, void*, F, int*, A::operation*`；`send_to`：`WSABUF*, N, const void*, int, F, A::operation*`；`recv/send`：`WSABUF*, N, F, bool, A::operation*`；取消对象用 `SOCKET, A::operation*` 构造。

- [ ] `B01` 只实现 `object` → `static_assert` 返回左值引用，重复获取地址相同、两 socket 的 impl 地址不同，两个 `impl.socket_` 各自等于原句柄。
- [ ] `B02` 固定平台门禁及 `native_service/native_impl` → 断言只有一个后端宏，getter 返回精确类型的引用；同 context 的两个 socket 共用 service，异 context 不共用。另用对应禁用宏做预期编译失败，不能靠测试程序返回 0 模拟。
- [ ] `B03` 暴露当前平台接收启动指针及 `cancellation` → 用 `std::is_invocable_r_v<void,...>` 按本平台真实 service 左值和完整参数逐个验证；`std::is_constructible_v` 核对取消对象构造参数。
- [ ] `B04` 暴露发送启动指针（epoll 复用同一 start）→ 校验发送签名、`native_non_blocking(impl,true,ec)` 可调用及 `is_open` 的开关变化；`close()` 后仍是同一 impl 地址。桥接失败不得继续 D。

## V · 扩展服务和视图（M1，前置 S）

改 `mmsg_socket_view.hpp`、`impl/mmsg_socket_view.ipp`、当前后端的 `detail/{reactive,win_iocp}/*_mmsg_service.hpp` 和相应 `impl/*.ipp`。V03 起由 `mmsg.hpp` 包含 view。模板定义在两种构建模式均可见，`.ipp` 随声明包含。参考 `basic_datagram_socket.hpp`、`execution_context.hpp::execution_context_service_base`、两个原生 Service 构造函数。

### 两个 Service 的相同外形

`active_service<P>` 按宏选择 `reactive_mmsg_service<P>` 或 `win_iocp_mmsg_service<P>`。**各自**继承 `A::execution_context_service_base<本类<P>>`，不继承原生 SocketService，不登记新的 socket 实现。公共接口如下，`K` 是非类型模板参数，`M` 从 span 推导：

```cpp
using implementation_type = native_impl<P>;
explicit service(asio::execution_context& ctx);
void shutdown() override;
template<kind K, class M>
N some(implementation_type& impl, span<M> msgs, F flags, EC& ec);
template<kind K, class M, class Handler, class E>
void async_some(implementation_type& impl, span<M> msgs, F flags,
                Handler& handler, const E& io_ex);
```

- 构造：基类用 `ctx`；缓存 `native_service<P>& socket_svc_ = use_service<native_service<P>>(ctx)`。epoll 另缓存 `A::reactor& reactor_` 并 `init_task()`；IOCP 另缓存 `A::win_iocp_io_context& iocp_`，均取自同一个 ctx。不得在每次 I/O 时查服务。
- `shutdown()` 为空：自己不拥有队列、socket 或线程，不能调用原生 `base_shutdown`。不实现 `construct/destroy/move_construct`。
- `some<K>` 调 [02](02-batch.md) 的 `preflight`，提前结果直接返回；其余 `sync_some<K>(socket_svc_,impl,prefix,ec)`，不自行补齐整批。
- `async_some<K>` 只在 R/I 中实现，签名不得改为接收 token 或 socket。`Handler&` 是可移动的实际 handler，不能在返回后保存其引用。

### `basic_mmsg_socket_view<P,E = asio::any_io_executor>`

类模板和推导指引都要求 `std::same_as<P,asio::ip::udp>`，前置声明和友元声明使用相同约束。公开 `protocol_type=P`、`executor_type=E`、`endpoint_type=typename P::endpoint`、`rebind_executor<E1>::other=basic_mmsg_socket_view<P,E1>`。`udp_mmsg_view` 为 `basic_mmsg_socket_view<asio::ip::udp>`。不同特化互为友元；不提供空构造和 `close/open/cancel`。仅有以下三个非静态字段：

```cpp
native_impl<P>* impl_;
active_service<P>* service_;
E executor_;
```

- `explicit basic_mmsg_socket_view(asio::basic_datagram_socket<P,E>& s)`：从 `object(s)` 取 `&get_implementation()`；以 `get_service().context()` 查一次 `active_service<P>`；复制 socket 的 executor。提供从相同 socket 类型推导 `<P,E>` 的 deduction guide，适配过 executor 的 socket 用推导而非强转到默认别名。
- `template<class E1> basic_mmsg_socket_view(const basic_mmsg_socket_view<P,E1>& v)`：仅当 `E` 能从 `const E1&` 构造时可用；直接复制两指针，直接初始化 executor，不重新查 service。保留普通复制/移动。`E get_executor() const noexcept` 返回副本。M3 的跨轮检查仅允许 [07](07-algorithms.md) 的 `view_access` 友元访问。
- `sync_impl<K>(R&& r,F f,EC& ec) const -> N`：`to_span<K,P>(forward<R>(r))` 后调用 `service_->template some<K>(*impl_,span,f,ec)`。`async_impl<K>` 见 [03](03-async.md)。视图从绑定起不能跨 socket 移动/重绑后继续使用。只销毁 view 不影响已创建的操作。

### 成员重载的唯一生成规则

`name` 与 `K` 固定对应：`sendmmsg_to_some → send_to`，`recvmmsg_from_some → recv_from`，M2 才公开 `sendmmsg_some → send`、`recvmmsg_some → recv`。**每个名字**生成下面六个 `const` 成员，不需要运行时代码生成器或宏。

```cpp
N name(R&& r, F f, EC& ec) const;          // sync_impl
N name(R&& r, EC& ec) const;               // f=0
N name(R&& r, F f) const;                  // local ec + throw_error
N name(R&& r) const;                       // f=0
decltype(auto) async_name(R&& r, F f, Token&& t = Token{}) const;
decltype(auto) async_name(R&& r, Token&& t = Token{}) const;
```

全部 `requires message_range<K,P,R>`，保留转发类型 R；异步模板 `Token = asio::default_completion_token_t<E>`，以 `asio::completion_token_for<Token,Sig>` 约束并排除可作 flags 的整数。无 flags 转发到有 flags，转发 token 时保留值类别。抛异常版本调用 `A::throw_error(ec,"实际函数名")`。任何错误码版本必须覆盖调用者传入的旧 ec。模板内部调用明确限定，不依赖全局 `::sendmmsg` 的重载查找。

- [ ] `V01` 只建当前 Service 和别名 → `use_service` 两次同址、跨 context 异址；销毁另一个 context 后当前 socket 仍能原生回环，不能手工销毁 Service。
- [ ] `V02` 接 `some<send_to>`、`some<recv_from>` → 通过原 impl 发送并接收一个非空包；预置错误码被清掉，长度和来源正确。
- [ ] `V03` 加 view 的构造、复制、推导、`get_executor` 和伞头 → 复制的 executor 等于 socket executor，析构所有 view 后 socket 仍打开；右值、const socket 和 `asio::generic::datagram_protocol::socket` 的构造/推导均被拒绝。
- [ ] `V04` 加 `rebind_executor` 与转换构造 → 对默认 view 使用 `use_awaitable_t<>::as_default_on` 后类型与 executor 正确，不复制 socket，先不实例化异步 I/O。
- [ ] `V05` 只接 `sendmmsg_to_some` 四个重载 → 扩展发两包到不同端口，原生分别收对；非零 flags 的 ec 和抛异常版本均精确报错且对端队列空。
- [ ] `V06` 只接 `recvmmsg_from_some` 四个重载 → 原生投 1 包，默认阻塞 socket 的 32 槽收 1 包后立即返回；第二槽哨兵不变，随后用户非阻塞空读报 `would_block`。
- [ ] `V07` 不改生产代码 → 两端都用同步 view 做 1 包最小闭环，再预排队 16 包单轮收全，核对各包序号、字节数、来源和尾槽。然后进入 A。
