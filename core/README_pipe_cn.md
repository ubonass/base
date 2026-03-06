# Pipe 模块

Aegix 项目的 Windows 命名管道 IPC 模块。源文件位于 `core/pipe.h` 与
`core/pipe.cc`，对外暴露三个类：

| 类 | 职责 |
|---|---|
| `core::Pipe` | 底层句柄封装 — 重叠 I/O、类型化读写 |
| `core::PipeServer` | 接受客户端循环 — 为每个客户端启动处理线程 |
| `core::PipeClient` | 自动重连的客户端循环 |

---

## `core::Pipe`

单个命名管道端点，使用**消息模式的重叠（异步）I/O**。  
构造函数接收逻辑名称 `base_name`（例如 `"MyApp"`），在内部拼接为完整路径
`\\.\pipe\<base_name>`（由私有函数 `MakePipePath` 完成宽字符转换）。

### 管道类型

```cpp
// 从服务端视角描述的数据流方向。
enum class Type : uint8_t {
    kInbound,   // 仅服务端读（客户端写）。
    kOutbound,  // 仅服务端写（客户端读）。
    kDuplex,    // 双向读写。
};
```

`CreateNamedPipeW` 的 `dwOpenMode` 按如下规则映射：

| `Type` | 服务端 `dwOpenMode` | 客户端 `dwDesiredAccess` |
|---|---|---|
| `kInbound` | `PIPE_ACCESS_INBOUND` | `GENERIC_WRITE` |
| `kOutbound` | `PIPE_ACCESS_OUTBOUND` | `GENERIC_READ` |
| `kDuplex` | `PIPE_ACCESS_DUPLEX` | `GENERIC_READ \| GENERIC_WRITE` |

所有管道均以 `PIPE_TYPE_MESSAGE | PIPE_READMODE_MESSAGE` 模式打开，即
**消息边界模式**：一次 `WriteFile` 对应一次完整的 `ReadFile`，消息不会被拆分或合并。
这与类型化 `Read<T>` / `Write<T>` 所需的语义完全吻合。

### 生命周期状态机

```
kUninitialized ──WaitForClient──► kListening ──客户端连接──► kConnected
kUninitialized ──Connect────────────────────────────────── ► kConnected
kConnected     ──WriteBytes──► kWriting ──完成──► kConnected
kConnected     ──ReadBytes───► kReading ──完成──► kConnected
任意状态        ──对端关闭────────────────────────────────── ► kPeerClosed
任意状态        ──Close()──────────────────────────────────► kClosed
```

`kPeerClosed` 与 `kClosed` 均满足私有方法 `CanConnect()` 的判断条件，因此同一个
`Pipe` 对象可以在上一次连接结束后**复用**，无需销毁再重建。

- `kPeerClosed`：由私有方法 `MarkDisconnected()` 设置——当传输过程中对端关闭句柄时触发。
- `kClosed`：由显式调用 `Close()` 设置。

### 公开 API

```cpp
explicit Pipe(std::string_view base_name, Type type);

// ---- 连接 ---------------------------------------------------------------

// 服务端：调用 CreateNamedPipeW，再调用 ConnectNamedPipe（重叠模式）。
// 若 ready_signal 非空，在管道句柄创建、ConnectNamedPipe 发起后（阻塞等待客户端
// 连接之前）调用 ready_signal->Set()，以通知同进程的 PipeClient 可以尝试连接。
// 若阻塞期间 Close() 被调用，或发生 OS 错误，返回 false。
NODISCARD bool WaitForClient(base::Event* ready_signal = nullptr);

// 客户端：调用 CreateFileW（OPEN_EXISTING | FILE_FLAG_OVERLAPPED）。
// 遇到 ERROR_PIPE_BUSY 时通过 WaitNamedPipeW(100 ms) 自动重试。
// 其他错误直接返回 false。
// server_expected=false 时将错误降级为 LOGD，避免跨进程重试场景下日志刷屏。
NODISCARD bool Connect(bool server_expected = true);

// 取消所有待定 I/O（CancelIoEx），关闭句柄。
// 会自旋等待所有阻塞中的 WaitForClient / WriteBytes / ReadBytes 确认取消后，
// 再关闭句柄。可从任意线程安全调用。
void Close();

// ---- 状态 ---------------------------------------------------------------
NODISCARD State GetState() const noexcept;
NODISCARD bool  IsConnected() const noexcept;

// ---- 类型化 I/O（T 必须满足 trivially_copyable）------------------------
template <typename T> NODISCARD bool Write(const T& value);
template <typename T> NODISCARD bool Read(T* out, int timeout_ms = 0);

// ---- 原始字节 I/O -------------------------------------------------------
NODISCARD bool WriteBytes(const void* data, size_t size);
NODISCARD bool ReadBytes(void* buffer, size_t size, int timeout_ms = 0);

// 返回构造时传入的逻辑名称。
std::string_view Name() const noexcept;
```

所有 I/O 方法均标注 `NODISCARD`，调用方**必须检查**返回值。

### 命名管道 API 与 TCP 的对照

Windows 命名管道的连接建立流程在结构上与 TCP 完全一致，只是 API 名称不同，
容易让人迷惑。下表把每个 Win32 调用与其 TCP 对应物并排列出，并用一句话说明各自的作用。

| TCP（BSD sockets） | 命名管道 Win32 API | 作用 |
|---|---|---|
| `socket()` | `CreateNamedPipeW()` | 在内核中分配一个端点并为其赋予地址（管道路径）。此时**尚未与任何对端连接**。 |
| `bind()` + `listen()` | *（合并在 `CreateNamedPipeW` 中）* | 命名管道的创建与监听是一步原子操作，没有独立的 bind/listen 阶段。 |
| `accept()` | `ConnectNamedPipe()` | **阻塞等待一个客户端连接。** 当对端完成附加后，调用返回（或完成重叠操作）。每次调用只接受一个客户端。 |
| `connect()` | `CreateFileW(OPEN_EXISTING)` | **客户端侧**：通过管道名称打开服务端端点。若服务端正在等待则立即成功；若所有实例均被占用则返回 `ERROR_PIPE_BUSY`。(如果成功，服务端的ConnectNamedPipe会成功返回) |
| `send()` / `recv()` | `WriteFile()` / `ReadFile()` | 在已建立的连接上传输数据。 |
| `close()` | `CloseHandle()` | 释放端点；对端下次 I/O 时收到管道断开错误。 |

**与 TCP 的关键区别**

- **没有 bind/listen 的拆分。** `CreateNamedPipeW` 一次完成两件事。
  `PIPE_UNLIMITED_INSTANCES` 标志允许用同一路径多次调用，创建一个独立监听
  端点池（`ServerThread` 中每个 `Pipe` 对象对应一个）。
- **消息边界。** 使用 `PIPE_TYPE_MESSAGE | PIPE_READMODE_MESSAGE` 后，OS
  端到端保留写入单元的边界，类似"可靠有序的 UDP 数据报"。TCP 是无内在分界
  的字节流。
- **仅限本机。** 命名管道使用 `\\.\pipe\` 命名空间，限于本地主机（或通过
  SMB 跨网络，不在本模块讨论范围内）。TCP 可以跨任意网络。
- **`ConnectNamedPipe` 是重叠的，`CreateFileW` 不是。** 服务端以
  `FILE_FLAG_OVERLAPPED` 发起 `ConnectNamedPipe` 并异步等待；客户端的
  `CreateFileW(OPEN_EXISTING)` 本身是同步完成的。客户端句柄上的
  `FILE_FLAG_OVERLAPPED` 只影响后续的 `ReadFile`/`WriteFile`，
  与连接过程本身无关。

---

### `WaitForClient` 逐步分析

`WaitForClient` 是服务端的连接入口。它依次完成两件 Win32 事情——**创建管道**和
**等待客户端**——并通过精心设计的重叠 I/O 管线确保整个等待过程可被 `Close()` 随时取消。

```
1. 前置检查：CanConnect() 须为真（state ∈ {kUninitialized, kPeerClosed, kClosed}）
2. CreateNamedPipeHandle()
     → CreateNamedPipeW(path, dwOpenMode | FILE_FLAG_OVERLAPPED,
                        PIPE_TYPE_MESSAGE | PIPE_READMODE_MESSAGE | PIPE_WAIT,
                        PIPE_UNLIMITED_INSTANCES, 0, 0, 0, nullptr)
     → 若返回 INVALID_HANDLE_VALUE：LOGE + 返回 false
3. ScopedHandle event_guard = CreateEvent(自动重置，初始未触发)
   → 若为 NULL：LOGE + CloseHandle(pipe) + 返回 false
   OVERLAPPED ov = {}; ov.hEvent = event_guard.get()
4. ConnectNamedPipe(pipe, &ov)
   可能结果：
   ┌─ ERROR_IO_PENDING     → 正常异步路径（最常见）
   ├─ ERROR_PIPE_CONNECTED → 客户端在 ConnectNamedPipe 被调用前就已连接
   │                         （罕见竞态：客户端在 CreateNamedPipeW 与
   │                          ConnectNamedPipe 之间的窗口期调用了 CreateFileW）
   └─ 其他错误             → CloseHandle(pipe)；返回 false
5. handle_ = pipe  （在阻塞前赋值，使 Close() 可通过 CancelIoEx 取消）
6. 若 already_connected → state_ = kConnected；返回 true   ← 快速路径
7. 若 ready_signal != nullptr → ready_signal->Set()
     （通知 PipeClient：服务端句柄已存在，可安全调用 Connect()）
   state_ = kListening
   // 此时 pending 必然为 true：already_connected 和所有错误路径均已提前退出。
   // ConnectNamedPipe 唯一剩余的返回值就是 ERROR_IO_PENDING。
   { ScopedUnlock unlock(&lock_);           ← 阻塞期间临时释放锁
     WaitForSingleObject(event_guard, INFINITE); }
   GetOverlappedResult(handle_, &ov, &unused, FALSE)
   若 ERROR_OPERATION_ABORTED → state_ = kUninitialized；返回 false
   若其他错误                 → MarkDisconnected()；返回 false
8. state_ = kConnected；返回 true
```

```c++
while (is_running_) {
    auto pipe = std::make_shared<Pipe>(...);  // 每轮 new 一个 Pipe 对象
    // ...
    pipe->WaitForClient(...)                  // 内部 CreateNamedPipeW
    // 接受成功后，pipe 的所有权 move 给 detached 线程
    // ServerThread 下一轮再 new 一个新的 Pipe
}
```



**为何使用栈上本地事件，而非成员变量 `write_event_` / `read_event_`？**  
每次调用 `WaitForClient` 都在栈上创建一个全新的事件，由 `ScopedHandle` 持有。
这是必要的：如果复用成员事件，上一次 `ConnectNamedPipe` 遗留的已触发状态会导致
下一次 `WaitForClient` 在等待前就立刻返回，产生虚假成功。栈上事件在
`WaitForClient` 返回后立即析构，不存在跨调用的状态残留。

**`ready_signal->Set()` 在阻塞等待之前触发。**  
此时管道句柄已存在于内核（`handle_` 已赋值），`PipeClient` 被唤醒后调用
`Connect()` 不会竞态失败。若在等待之后才触发，客户端将无信号可等，进而
退化为 100 ms 重试轮询。

**`already_connected` 快速路径（Step 6）。**  
若客户端在 `CreateNamedPipeW` 与 `ConnectNamedPipe` 之间的极短窗口内调用了
`CreateFileW`，OS 会立即排队连接，`ConnectNamedPipe` 返回 `FALSE` /
`ERROR_PIPE_CONNECTED`。函数直接 early-return `true`，`state_ = kConnected`
——不调用 `ready_signal->Set()`（已连接的客户端不需要该信号；
下一次 `WaitForClient` 迭代会为下一个客户端触发信号），不设置 `kListening`。

**为何 Step 6 之后不需要 `if (pending)` 判断？**  
在 `already_connected` 快速路径（Step 6）和错误检查（Step 4）均已提前退出后，
`ConnectNamedPipe` 唯一剩余的返回值就是 `ERROR_IO_PENDING`。因此到达
 Step 7 时 `pending` 必然为 `true`，等待路径无条件执行即可。

---

### `Connect` 逐步分析

`Connect` 是客户端侧的入口，使用 `CreateFileW` 打开已监听服务端管道的客户端端点。

```
1. 前置检查：CanConnect() 须为真
2. 循环：
     a. OpenNamedPipeHandle()
          → CreateFileW(path, access, FILE_SHARE_READ|FILE_SHARE_WRITE,
                        nullptr, OPEN_EXISTING, FILE_FLAG_OVERLAPPED, nullptr)
          access 是 Type 相对于服务端的反向映射：
            kInbound  → GENERIC_WRITE   （服务端读  → 客户端写）
            kOutbound → GENERIC_READ    （服务端写  → 客户端读）
            kDuplex   → GENERIC_READ | GENERIC_WRITE
        → 若句柄有效：退出循环
     b. GetLastError()
        ┌─ ERROR_PIPE_BUSY：
        │    LOGW "busy, retrying..."
        │    WaitNamedPipeW(path, 100 ms)
        │      → 超时：记录日志 + 返回 false
        │      → 成功：继续循环，重新尝试 CreateFileW
        └─ 其他错误（如 ERROR_FILE_NOT_FOUND — 服务端尚未运行）：
             若 server_expected → LOGE；否则 → LOGD
             返回 false
3. handle_ = opened
4. state_ = kConnected；返回 true
```

**`CreateFileW` 本身是同步的；`FILE_FLAG_OVERLAPPED` 是为后续 I/O 准备的。**  
以 `OPEN_EXISTING` 打开已存在的命名管道，`CreateFileW` 同步完成，不存在异步连接阶段。
`FILE_FLAG_OVERLAPPED` 的作用是让后续 `ReadFile` / `WriteFile` 在重叠模式下运行，
这是 `ReadBytes` / `WriteBytes` 的必要条件。

**`ERROR_PIPE_BUSY` 与 `ERROR_FILE_NOT_FOUND` 的区别。**  
`ERROR_PIPE_BUSY` 表示服务端管道**存在**，但所有实例均被其他客户端占用。
`WaitNamedPipeW(100 ms)` 等待某个槽位释放后继续重试。其他错误（最常见的是
`ERROR_FILE_NOT_FOUND`，即服务端根本未运行）表示管道不存在，立即重试毫无意义——
`Connect` 返回 `false`，由上层 `PipeClient::ClientThread` 负责 100 ms 退避重试。

**`server_expected` 只影响日志级别，不影响行为。**  
跨进程场景下，`PipeClient` 可能在服务端启动前重试数秒。每次失败都记录 LOGE 会
刷屏日志。传入 `server_expected = false` 将这些消息降级为 LOGD，而在确实应该
已有服务端的测试或场景中仍保持 LOGE 级别。

---

### 重叠 I/O 机制详解

每次读写均通过 `OVERLAPPED` 结构发起，其 `hEvent` 字段指向**预分配的自动重置事件句柄**
（成员变量 `write_event_` / `read_event_`，类型为原始 `HANDLE`）。这里必须使用原始
句柄而非 `base::Event`，因为 `base::Event` 的内部句柄是私有的，无法赋给
`OVERLAPPED.hEvent`。

`WaitForClient` 是一个例外：它通过 `ScopedHandle` RAII 包装器在**栈上**分配一个本地
事件句柄，保证每个并发监听实例拥有独立、可取消的等待句柄。

三条阻塞路径（`WaitForClient`、`WriteBytes`、`ReadBytes`）的完成阶段统一委托给私有方法
`FinishOverlapped`：

```
FinishOverlapped(pending, event, ov, expected_bytes, timeout_ms, op)
  若 pending 为真:
    若 timeout_ms > 0:
      WaitForSingleObject(event, timeout_ms)   ← 通过 ScopedUnlock 临时释放 lock_
      若 WAIT_TIMEOUT → MarkDisconnected()，返回 false
    否则:
      WaitForSingleObject(event, INFINITE)     ← 通过 ScopedUnlock 临时释放 lock_
  GetOverlappedResult(handle_, &ov, &bytes, FALSE)
  若 ERROR_OPERATION_ABORTED → state_ = kConnected，返回 false（被 Close() 取消）
  若其他错误               → MarkDisconnected()，返回 false
  若 bytes != expected_bytes → MarkDisconnected()，返回 false
  state_ = kConnected；返回 true
```

关键设计：`lock_` 仅在**阻塞等待期间**通过 `ScopedUnlock` 临时释放，等待返回后立即
重新持锁，再调用 `GetOverlappedResult`。这个"窄释放"窗口是实现 `Close()` 可从其他
线程安全取消而不死锁的核心所在。

### 线程安全分析

`lock_`（`base::Mutex`）保护对 `handle_`、`state_` 及 `OVERLAPPED` 结构的所有访问。

| 场景 | 机制 |
|---|---|
| 另一线程调用 `Close()`，同时本线程阻塞于 I/O | `CancelIoEx` → 阻塞调用返回 `ERROR_OPERATION_ABORTED` → 更新状态并释放锁 → `Close()` 重新持锁，关闭句柄 |
| `Close()` 自旋等待 | 循环检测 `state_ == kListening/kWriting/kReading`，通过 `ScopedUnlock` 让出锁，直到阻塞调用退出并更新状态 |
| 同方向并发 I/O（如两个同时 `Write`） | **不支持**，行为未定义 |

### 私有辅助组件

| 组件 | 用途 |
|---|---|
| `CanConnect()` | 判断是否可发起（重）连接：状态为 `kUninitialized`、`kPeerClosed`、`kClosed` 之一时返回 `true` |
| `MarkDisconnected()` | `CloseHandle(handle_)`，置 `state_ = kPeerClosed`；必须在持 `lock_` 时调用 |
| `FinishOverlapped(...)` | 等待完成、校验字节数、更新状态；详见上节 |
| `CreateNamedPipeHandle()` | 封装 `CreateNamedPipeW`，附带 `FILE_FLAG_OVERLAPPED \| PIPE_TYPE_MESSAGE` |
| `OpenNamedPipeHandle()` | 封装 `CreateFileW`，访问标志与 `Type` 相反 |
| `MakePipePath(base_name)` | 将 ASCII `base_name` 拓宽为 `L"\\\\.\\pipe\\<base_name>"` |
| `FormatLastError(code)` | `FormatMessageA` → 去除尾部换行的窄字符串，用于日志 |
| `ScopedHandle` | 栈上 RAII `HANDLE` 关闭器（用于 `WaitForClient`） |

---

## `core::PipeServer`

**顺序接受**多个客户端——同一时刻最多只有一个管道处于监听状态。每个接受的连接通过
用户提供的 `ClientHandler` 分发到一个**分离（detached）线程**。

```cpp
// 每个接受的客户端连接均在独立线程上调用此回调。
// instance_id 是每个 PipeServer 实例独立的单调递增计数器，从 1 起。
using ClientHandler = std::function<void(Pipe&, uint32_t instance_id)>;
```

### 方法

```cpp
NODISCARD bool Start(std::string_view base_name, Pipe::Type, ClientHandler);
NODISCARD bool Stop();
NODISCARD bool IsRunning() const;
base::Event*   GetReadyEvent();  // 传给 PipeClient::Start，用于同进程同步
```

`~PipeServer()` 若仍在运行，析构时自动调用 `Stop()`。

### 使用示例

```cpp
core::PipeServer server;
server.Start("MyPipe", core::Pipe::Type::kDuplex,
    [](core::Pipe& pipe, uint32_t id) {
        // 每个客户端独占一个专用线程
        MyRequest req{};
        while (pipe.Read(&req)) {
            MyResponse resp = Process(req);
            if (!pipe.Write(resp)) break;
        }
    });

// 任意线程调用：
server.Stop();
```

### 接受循环（`ServerThread`）逐步分析

```
循环（is_running_ 为真时）：
  1. 构造 shared_ptr<Pipe>
  2. 加锁 pipe_list_mutex_：
       a. 再次检查 is_running_——若 Stop() 已运行则退出
       b. 从 pipe_list_ 中清除已过期的 weak_ptr
       c. 将新的 weak_ptr 压入列表
     解锁
  3. pipe->WaitForClient(&ready_event_)
       — ready_event_ 在管道句柄创建、ConnectNamedPipe 发起后触发，
         通知 PipeClient 可以尝试 Connect()
  4. 成功时：
       id = instance_id_counter_.fetch_add(1) + 1
       SpawnDetached(捕获 handler_、base_name_、pipe、id 的 lambda)
  5. 失败时：
       若 is_running_ 为真，记录错误；否则记录调试信息（被 Stop() 取消）
     continue
```

### Stop 竞态修复（Bug #2）

**竞态场景**：`Stop()` 清空 `pipe_list_` 后，`ServerThread` 又打开了一个新管道，
但此时没有任何代码能取消它，导致 `Finalize()` 永久挂起。

**修复**：令双方共享同一把锁 `pipe_list_mutex_`：

```
Stop()：                              ServerThread()：
  lock(pipe_list_mutex_)               lock(pipe_list_mutex_)
  is_running_ = false                  若 !is_running_：退出    ← 在此检查
  关闭所有管道                           压入 pipe
  清空列表                               解锁
  解锁                                  WaitForClient(...)     ← 已检查，安全
  server_thread_.Finalize()
```

由于 `is_running_` 只在持 `pipe_list_mutex_` 时被设为 `false`，而 `ServerThread`
在**同一把锁**保护下、在调用 `WaitForClient` 之前检查它，双方完全串行化，竞态消除。

### Handler 生命周期修复（Bug #1）

分离线程的 lambda **按值捕获** `handler_` 与 `base_name_`：

```cpp
auto handler_copy = handler_;
auto name_copy    = base_name_;
SpawnDetached([handler_copy, name_copy, p = std::move(pipe), id]() { ... });
```

若 `PipeServer` 在客户端会话结束前被销毁，捕获的副本会独立于 `*this` 存活，
不会出现悬空引用。

### 实例 ID 计数器修复（Bug #3）

`instance_id_counter_` 是 `std::atomic<uint32_t>` **成员变量**（非 `static`），
每个 `PipeServer` 实例独立维护自己从 1 起的单调计数序列。若改为静态变量，进程内所有
实例将共享同一个计数器，ID 语义混乱。

---

## `core::PipeClient`

自动重连的客户端。`ClientThread` 循环执行：等待服务端就绪 → 连接 → 调用 handler →
若 handler 返回 `true` 则重连，返回 `false` 则退出。

```cpp
// 返回 true → 连接结束后重连；false → 退出循环。
using Handler = std::function<bool(Pipe&)>;
```

### 方法

```cpp
NODISCARD bool Start(std::string_view base_name,
                     Pipe::Type type,
                     base::Event* server_ready,   // nullptr = 跨进程模式
                     Handler handler);
NODISCARD bool Stop();
NODISCARD bool IsRunning() const;
```

`~PipeClient()` 若仍在运行，析构时自动调用 `Stop()`。

### 使用示例 — 同进程

```cpp
core::PipeServer server;
server.Start("MyPipe", core::Pipe::Type::kDuplex, serverHandler);

core::PipeClient client;
client.Start("MyPipe", core::Pipe::Type::kDuplex,
             server.GetReadyEvent(),          // 通过 ready event 同步
             [](core::Pipe& pipe) -> bool {
                 // 发送 / 接收 ...
                 return false;                // 不重连
             });

client.Stop();
server.Stop();
```

### 使用示例 — 跨进程

```cpp
core::PipeClient client;
client.Start("MyPipe", core::Pipe::Type::kDuplex,
             nullptr,                         // 服务端在独立进程中
             [](core::Pipe& pipe) -> bool {
                 // 发送 / 接收 ...
                 return false;
             });

client.Stop();   // 阻塞直到 handler 线程退出
```

### 客户端循环（`ClientThread`）逐步分析

```
循环（is_running_ 为真时）：
  1. 若 server_ready_event_ 非空：
       Wait(100 ms 超时)
       超时 → continue（重新检查 is_running_）
       若 !is_running_：
         重新 Set 事件（让其他等待的客户端也能唤醒）
         退出
  2. 加锁 start_mutex_：
       再次检查 is_running_
       pipe_.emplace(base_name_, type_)
     解锁
  3. pipe_->Connect(server_expected=false)
       失败时：
         若 is_running_ 且无 ready event → sleep 100 ms（避免空转）
         pipe_.reset()；continue
  4. reconnect = handler_(*pipe_)
  5. pipe_.reset()
  6. 若 !reconnect → 退出
```

### ready event 协议与跨进程行为（Bug #4）

`server_ready` 可以合法地为 `nullptr`（跨进程场景，服务端在独立进程中）。
此前代码对此做了断言，会导致进程崩溃；修复后此为正常代码路径。

**同进程（server_ready 非空）**：
- `PipeServer::ready_event_` 是**自动重置**事件，每次 `WaitForClient` 调用只唤醒一个
  等待中的客户端。
- 若 `Stop()` 在客户端等待期间触发，客户端会在退出前重新调用
  `server_ready_event_->Set()`，使其他被阻塞的客户端得以正常排空。

**跨进程（server_ready 为 nullptr）**：
- 客户端直接尝试 `Connect()`；失败则 sleep 100 ms 后重试，直到服务端出现或
  `Stop()` 被调用。

---

## 数据布局约束

`Read<T>` / `Write<T>` 基于字节级内存复制，因此 `T` 必须满足
`std::is_trivially_copyable`。**服务端与客户端必须使用完全相同的结构体布局**（字段
顺序、大小、对齐填充均须一致）。跨进程通信时，建议使用显式固定宽度类型（`uint32_t`、
定长 `char[]`），避免指针或虚函数表。

来自 `demos/` 的示例：

```cpp
struct Request  { uint32_t id; char message[60]; };  // 64 字节
struct Response { uint32_t id; char result[60];  };  // 64 字节
```

---

## 端到端示例（跨进程回显）

**服务端** （`pipe_server_demo.cc`）：

```cpp
core::PipeServer server;
server.Start("AegixDemo", core::Pipe::Type::kDuplex,
    [](core::Pipe& pipe, uint32_t id) {
        Request req{};
        while (pipe.Read(&req)) {
            Response resp{};
            resp.id = req.id;
            std::snprintf(resp.result, sizeof(resp.result),
                          "Echo: %s", req.message);
            if (!pipe.Write(resp)) break;
        }
    });

// 等待 Ctrl+C 后：
server.Stop();
```

**客户端** （`pipe_client_demo.cc`）：

```cpp
core::PipeClient client;
client.Start("AegixDemo", core::Pipe::Type::kDuplex,
    /*server_ready=*/nullptr,
    [](core::Pipe& pipe) -> bool {
        for (uint32_t i = 1; i <= 5; ++i) {
            Request req{i, {}};
            std::snprintf(req.message, sizeof(req.message),
                          "Hello from client (msg %u)", i);
            if (!pipe.Write(req)) break;

            Response resp{};
            if (!pipe.Read(&resp)) break;
            std::printf("服务端回复：%s\n", resp.result);
        }
        return false;  // 不重连
    });

client.Stop();
```

---

## 已知限制

* **顺序接受** — `PipeServer` 同一时刻仅监听一个管道。当某个客户端会话正在进行时，
  另一客户端尝试连接会收到 `ERROR_PIPE_BUSY` 并需自行重试。（虽然 `CreateNamedPipeW`
  传入了 `PIPE_UNLIMITED_INSTANCES`，但接受循环并未预先创建多个监听实例。）
* **固定长度消息** — `ReadBytes` 精确读取 `size` 字节，不支持可变长度载荷。
  如需传输变长数据，调用方须自行设计协议（例如固定头部包含长度字段）。
* **仅限 Windows** — 实现使用 `CreateNamedPipeW`、`ConnectNamedPipe`、`CancelIoEx`
  等专属 Win32 API。
