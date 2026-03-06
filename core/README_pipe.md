# Pipe Module

Windows named-pipe IPC for the Aegix project. The module lives in
`core/pipe.h` and `core/pipe.cc` and provides three classes:

| Class | Role |
|-------|------|
| `core::Pipe` | Low-level handle wrapper — overlapped I/O, typed read/write |
| `core::PipeServer` | Accept loop — spawns a handler thread per client |
| `core::PipeClient` | Auto-reconnecting client loop |

---

## `core::Pipe`

A single named-pipe endpoint with **message-mode overlapped (async) I/O**.
The full UNC path `\\.\pipe\<base_name>` is built internally from the logical
`base_name` supplied to the constructor.

### Pipe type

```cpp
// Data-flow direction as seen from the server side.
enum class Type : uint8_t {
    kInbound,   // Server reads only  (client writes).
    kOutbound,  // Server writes only (client reads).
    kDuplex,    // Both sides read and write.
};
```

When `CreateNamedPipeW` is called, `Type` maps to the `dwOpenMode` flags
(`PIPE_ACCESS_INBOUND`, `PIPE_ACCESS_OUTBOUND`, `PIPE_ACCESS_DUPLEX`).
On the client side (`OpenNamedPipeHandle`), the access flags are inverted:
`kInbound` → `GENERIC_WRITE`, `kOutbound` → `GENERIC_READ`,
`kDuplex` → `GENERIC_READ | GENERIC_WRITE`.

The pipe is always opened with `PIPE_TYPE_MESSAGE | PIPE_READMODE_MESSAGE`,
which means the OS preserves **message boundaries**: a single `WriteFile` call
on one end is received as a single `ReadFile` call on the other, never split
or coalesced. This is the right default for typed `Read<T>` / `Write<T>`.

### Lifecycle

```
kUninitialized ──WaitForClient──► kListening ──client connects──► kConnected
kUninitialized ──Connect──────────────────────────────────────── ► kConnected
kConnected     ──WriteBytes──► kWriting ──done──► kConnected
kConnected     ──ReadBytes───► kReading ──done──► kConnected
any            ──peer closes──────────────────────────────────── ► kPeerClosed
any            ──Close()──────────────────────────────────────── ► kClosed
```

Both `kPeerClosed` and `kClosed` satisfy the private `CanConnect()` predicate,
so the same `Pipe` object can be reused for a fresh connection without being
destroyed and recreated.  `kPeerClosed` is set by `MarkDisconnected()` when
the remote side closes the handle mid-transfer; `kClosed` is set by an
explicit `Close()` call.

### Public API

```cpp
explicit Pipe(std::string_view base_name, Type type);

// ---- Connection ----------------------------------------------------------

// Server side: calls CreateNamedPipeW then ConnectNamedPipe (overlapped).
// If ready_signal is non-null, calls ready_signal->Set() once the pipe handle
// exists and ConnectNamedPipe has been issued — before blocking on the client.
// Returns false if Close() is called while waiting, or on OS error.
NODISCARD bool WaitForClient(base::Event* ready_signal = nullptr);

// Client side: calls CreateFileW (OPEN_EXISTING | FILE_FLAG_OVERLAPPED).
// Retries automatically on ERROR_PIPE_BUSY via WaitNamedPipeW(100 ms).
// Returns false immediately for any other error (pipe not yet listening, etc.).
// Set server_expected=false to suppress LOGE, emitting LOGD instead.
NODISCARD bool Connect(bool server_expected = true);

// Cancel all pending overlapped I/O (CancelIoEx) and close the handle.
// Spin-waits for any blocked WaitForClient / WriteBytes / ReadBytes to
// acknowledge the cancellation before closing the handle.
// Safe to call from any thread.
void Close();

// ---- State ---------------------------------------------------------------
NODISCARD State GetState() const noexcept;
NODISCARD bool  IsConnected() const noexcept;

// ---- Typed I/O (T must be trivially copyable) ----------------------------
template <typename T> NODISCARD bool Write(const T& value);
template <typename T> NODISCARD bool Read(T* out, int timeout_ms = 0);

// ---- Raw I/O -------------------------------------------------------------
NODISCARD bool WriteBytes(const void* data, size_t size);
NODISCARD bool ReadBytes(void* buffer, size_t size, int timeout_ms = 0);

// Returns the base name passed to the constructor (e.g. "MyApp").
std::string_view Name() const noexcept;
```

All I/O methods are marked `NODISCARD`: callers must check the return value.

### Named-pipe APIs vs. TCP — conceptual mapping

Windows named-pipe connection setup is structurally identical to TCP, but the
API names are different enough to cause confusion. The table below maps each
Win32 call to its TCP counterpart and explains what it does in one sentence.

| TCP (BSD sockets) | Named-pipe Win32 API | Role |
|---|---|---|
| `socket()` | `CreateNamedPipeW()` | Allocate a kernel endpoint and give it an address (the pipe path). The handle is **not yet connected** to any peer. |
| `bind()` + `listen()` | *(bundled into `CreateNamedPipeW`)* | Named-pipe creation and listening are a single atomic call; there is no separate bind/listen step. |
| `accept()` | `ConnectNamedPipe()` | **Block until one client connects.** Returns (or completes the overlapped operation) when a peer has attached. Exactly one client per call. |
| `connect()` | `CreateFileW(OPEN_EXISTING)` | **Client side**: open the server's endpoint by name. Succeeds immediately if a server is waiting, fails with `ERROR_PIPE_BUSY` if all instances are occupied. |
| `send()` / `recv()` | `WriteFile()` / `ReadFile()` | Transfer data over the established connection. |
| `close()` | `CloseHandle()` | Release the endpoint; peer receives a broken-pipe error on its next I/O. |

**Key differences from TCP**

- **No bind/listen split.** `CreateNamedPipeW` does both in one call. The
  `PIPE_UNLIMITED_INSTANCES` flag lets you call it multiple times with the
  same path to create a pool of independent listening endpoints (one per
  `Pipe` object in `ServerThread`).
- **Message boundaries.** With `PIPE_TYPE_MESSAGE | PIPE_READMODE_MESSAGE`
  the OS preserves write-unit boundaries end-to-end, like UDP datagrams over
  a reliable ordered channel. TCP is a byte stream with no inherent framing.
- **Local machine only.** Named pipes use the `\\.\pipe\` namespace and are
  restricted to the local host (or optionally over SMB, which is out of scope
  here). TCP can span any network.
- **`ConnectNamedPipe` is overlapped, `CreateFileW` is not.** The server
  issues `ConnectNamedPipe` with `FILE_FLAG_OVERLAPPED` and waits
  asynchronously; the client's `CreateFileW(OPEN_EXISTING)` completes
  synchronously. The `FILE_FLAG_OVERLAPPED` on the client handle only affects
  subsequent `ReadFile`/`WriteFile` calls, not the connection itself.

---

### `WaitForClient` — step by step

`WaitForClient` is the server-side connection entry point. It does two Win32
calls in sequence — **create the pipe** and **wait for a client** — with
careful overlapped plumbing to keep `Close()` cancellable throughout.

```
1. Guard: CanConnect() must be true (state ∈ {kUninitialized, kPeerClosed, kClosed})
2. CreateNamedPipeHandle()
     → CreateNamedPipeW(path, dwOpenMode | FILE_FLAG_OVERLAPPED,
                        PIPE_TYPE_MESSAGE | PIPE_READMODE_MESSAGE | PIPE_WAIT,
                        PIPE_UNLIMITED_INSTANCES, 0, 0, 0, nullptr)
     → on INVALID_HANDLE_VALUE: LOGE + return false
3. ScopedHandle event_guard = CreateEvent(auto-reset, initially unsignaled)
   → if NULL: LOGE + CloseHandle(pipe) + return false
   OVERLAPPED ov = {}; ov.hEvent = event_guard.get()
4. ConnectNamedPipe(pipe, &ov)
   Possible outcomes:
   ┌─ ERROR_IO_PENDING     → normal async path (most common)
   ├─ ERROR_PIPE_CONNECTED → client connected before ConnectNamedPipe was called
   │                         (rare race: client called CreateFileW in the narrow
   │                          window between CreateNamedPipeW and ConnectNamedPipe)
   └─ any other error      → CloseHandle(pipe); return false
5. handle_ = pipe  (assigned before blocking so Close() can cancel via CancelIoEx)
6. if already_connected → state_ = kConnected; return true   ← fast path
7. if ready_signal != nullptr → ready_signal->Set()
     (signals PipeClient: the server-side handle exists, Connect() is safe)
   state_ = kListening
   // At this point pending is always true: already_connected and all error
   // paths have exited.  The only remaining ConnectNamedPipe outcome is
   // ERROR_IO_PENDING.
   { ScopedUnlock unlock(&lock_);          ← release lock while blocking
     WaitForSingleObject(event_guard, INFINITE); }
   GetOverlappedResult(handle_, &ov, &unused, FALSE)
   if ERROR_OPERATION_ABORTED → state_ = kUninitialized; return false
   if other error             → MarkDisconnected(); return false
8. state_ = kConnected; return true
```

**Why a stack-local event instead of the member `write_event_` / `read_event_`?**  
Each call to `WaitForClient` creates a *fresh* event on the stack, owned by
`ScopedHandle`. This is necessary because the server may destroy the `Pipe`
object between connections, and a leftover signalled member event from a
previous `ConnectNamedPipe` would cause the next `WaitForClient` to return
immediately with a spurious success. The stack event is destroyed when
`WaitForClient` returns, so there is no carryover.

**`ready_signal->Set()` fires before the blocking wait.**  
This is the correct moment: the pipe handle already exists in the kernel
(`handle_` is assigned), so a `PipeClient` woken up at this point will
succeed on `Connect()` without racing. Firing it *after* the wait would
be too late — the client would have no signal to wait on.

**`already_connected` fast path (step 6).**  
If a client calls `CreateFileW` in the narrow window between
`CreateNamedPipeW` and `ConnectNamedPipe`, the OS queues the connection
immediately. `ConnectNamedPipe` then returns `FALSE` / `ERROR_PIPE_CONNECTED`
instead of `ERROR_IO_PENDING`. The function early-returns `true` with
`state_ = kConnected` — no `ready_signal->Set()` is called (the connected
client does not need it; the next `WaitForClient` iteration will fire the
signal for the next client), no `kListening` state is set.

**Why is `if (pending)` not needed after step 6?**  
After the `already_connected` early return (step 6) and the error check
(step 4), the only remaining `ConnectNamedPipe` outcome is
`ERROR_IO_PENDING`.  `pending` is therefore always `true` at step 7, so
the wait path executes unconditionally.

---

### `Connect` — step by step

`Connect` is the client-side counterpart. It opens the *client end* of an
already-listening server pipe using `CreateFileW`.

```
1. Guard: CanConnect() must be true
2. Loop:
     a. OpenNamedPipeHandle()
          → CreateFileW(path, access, FILE_SHARE_READ|FILE_SHARE_WRITE,
                        nullptr, OPEN_EXISTING, FILE_FLAG_OVERLAPPED, nullptr)
          access is the INVERSE of Type as seen from the server:
            kInbound  → GENERIC_WRITE   (server reads  → client writes)
            kOutbound → GENERIC_READ    (server writes → client reads)
            kDuplex   → GENERIC_READ | GENERIC_WRITE
        → if handle is valid: break
     b. GetLastError()
        ┌─ ERROR_PIPE_BUSY:
        │    LOGW "busy, retrying..."
        │    WaitNamedPipeW(path, 100 ms)
        │      → timeout: log + return false
        │      → success:  try CreateFileW again (loop continues)
        └─ any other error (e.g. ERROR_FILE_NOT_FOUND — server not running):
             if server_expected → LOGE; else → LOGD
             return false
3. handle_ = opened
4. state_ = kConnected; return true
```

**`CreateFileW` is synchronous here; overlapped mode is set for future I/O.**  
Opening an existing named pipe with `CreateFileW` + `OPEN_EXISTING` completes
synchronously — there is no async connect phase on the client side. The
`FILE_FLAG_OVERLAPPED` flag is set so that subsequent `ReadFile` / `WriteFile`
calls on the same handle operate in overlapped mode (required by
`ReadBytes` / `WriteBytes`).

**`ERROR_PIPE_BUSY` vs. `ERROR_FILE_NOT_FOUND`.**  
`ERROR_PIPE_BUSY` means the server pipe *exists* but all instances are
currently occupied by other clients. `WaitNamedPipeW(100 ms)` yields until
a slot becomes free, then the loop retries. Any other error (most commonly
`ERROR_FILE_NOT_FOUND` when the server is not running yet) means the pipe
does not exist at all — retrying immediately would be pointless, so `Connect`
returns `false` and the caller (`PipeClient::ClientThread`) handles the
100 ms back-off and retry loop.

**`server_expected` controls log level, not behaviour.**  
When `PipeClient` retries in a cross-process scenario the server may
legitimately be absent for seconds. Logging every failed attempt at LOGE
would flood the log. Passing `server_expected = false` downgrades those
messages to LOGD, while still surfacing them at LOGE in tests or situations
where the server *should* already be running.

---

### Overlapped I/O mechanics

Every read and write is issued with an `OVERLAPPED` struct whose `hEvent` is
a **pre-allocated auto-reset event handle** (`write_event_` / `read_event_`)
stored as raw `HANDLE` rather than `base::Event`. This is necessary because
`OVERLAPPED.hEvent` requires a plain Win32 `HANDLE` and `base::Event`'s
internal handle is private.

`WaitForClient` is different: it allocates its event on the **stack** using a
`ScopedHandle` RAII wrapper, so each concurrent listening instance has its
own, independently cancellable wait handle.

All three blocking paths delegate to the private helper `FinishOverlapped`:

```
FinishOverlapped(pending, event, ov, expected_bytes, timeout_ms, op)
  if pending:
    if timeout_ms > 0:
      WaitForSingleObject(event, timeout_ms)   ← releases lock_ via ScopedUnlock
      on WAIT_TIMEOUT → MarkDisconnected(), return false
    else:
      WaitForSingleObject(event, INFINITE)     ← releases lock_ via ScopedUnlock
  GetOverlappedResult(handle_, &ov, &bytes, FALSE)
  if ERROR_OPERATION_ABORTED → state_ = kConnected, return false  (cancelled)
  if other error             → MarkDisconnected(), return false
  if bytes != expected_bytes → MarkDisconnected(), return false
  state_ = kConnected; return true
```

The key design point: `lock_` is released **only during the blocking wait**
(`ScopedUnlock`), then re-acquired before calling `GetOverlappedResult`.
This narrow unlock window is what makes `Close()` safe to call from another
thread without a deadlock.

### Thread-safety

`lock_` (a `base::Mutex`) guards all access to `handle_`, `state_`, and the
`OVERLAPPED` structs. The patterns are:

| Scenario | Mechanism |
|---|---|
| `Close()` while `WaitForClient` / `WriteBytes` / `ReadBytes` blocking | `CancelIoEx` → blocked call returns `ERROR_OPERATION_ABORTED` → releases lock → `Close()` re-acquires and closes handle |
| `Close()` spin-wait | Loops on `state_ == kListening/kWriting/kReading`, yielding the lock via `ScopedUnlock` until the blocking call exits and updates state |
| Concurrent I/O in the same direction | **Not supported** — issuing two simultaneous `Write` calls on the same `Pipe` is undefined behaviour |

### Private helpers

| Helper | Purpose |
|---|---|
| `CanConnect()` | Returns `true` for states `kUninitialized`, `kPeerClosed`, `kClosed` |
| `MarkDisconnected()` | `CloseHandle(handle_)`, sets `state_ = kPeerClosed`; must be called under `lock_` |
| `FinishOverlapped(...)` | Awaits completion, validates byte count, updates state; see above |
| `CreateNamedPipeHandle()` | Wraps `CreateNamedPipeW` with `FILE_FLAG_OVERLAPPED | PIPE_TYPE_MESSAGE` |
| `OpenNamedPipeHandle()` | Wraps `CreateFileW` with `FILE_FLAG_OVERLAPPED`; access flags inverted from `Type` |
| `MakePipePath(base_name)` | Widens ASCII `base_name` to `L"\\\\.\\pipe\\<base_name>"` |
| `FormatLastError(code)` | `FormatMessageA` → trimmed narrow string, for logging |
| `ScopedHandle` | Stack-local RAII `HANDLE` closer (used in `WaitForClient`) |

---

## `core::PipeServer`

Accepts multiple clients **sequentially** — at most one pipe is in the
listening state at any time. Each accepted connection is dispatched to a
**detached** `PlatformThread` via a user-supplied `ClientHandler`.

```cpp
// Invoked on a dedicated thread for every accepted connection.
// instance_id is a per-PipeServer monotonic counter starting from 1.
using ClientHandler = std::function<void(Pipe&, uint32_t instance_id)>;
```

### Methods

```cpp
NODISCARD bool Start(std::string_view base_name, Pipe::Type, ClientHandler);
NODISCARD bool Stop();
NODISCARD bool IsRunning() const;
base::Event*   GetReadyEvent();  // pass to PipeClient::Start for in-process use
```

`~PipeServer()` calls `Stop()` automatically if still running.

### Usage

```cpp
core::PipeServer server;
server.Start("MyPipe", core::Pipe::Type::kDuplex,
    [](core::Pipe& pipe, uint32_t id) {
        // Runs on a dedicated thread per client.
        MyRequest req{};
        while (pipe.Read(&req)) {
            MyResponse resp = Process(req);
            if (!pipe.Write(resp)) break;
        }
    });

// ... later, from any thread:
server.Stop();
```

### Accept loop (`ServerThread`) — step by step

```
loop while is_running_:
  1. Construct shared_ptr<Pipe>
  2. Lock pipe_list_mutex_:
       a. Re-check is_running_ — break if Stop() already ran
       b. Prune expired weak_ptrs from pipe_list_
       c. Push the new weak_ptr
     Unlock
  3. pipe->WaitForClient(&ready_event_)
       — ready_event_ fires once the pipe handle exists and ConnectNamedPipe
         has been issued, signalling PipeClient to attempt Connect()
  4. On success:
       id = instance_id_counter_.fetch_add(1) + 1
       SpawnDetached(lambda capturing handler_, base_name_, pipe, id)
  5. On failure:
       if (is_running_) log error; else log debug (cancelled by Stop())
     continue
```

### Stop race fix (Bug #2)

The race is between `Stop()` clearing `pipe_list_` and `ServerThread` opening
a new pipe that nobody will ever cancel. The fix serialises both sides under
`pipe_list_mutex_`:

```
Stop():                           ServerThread():
  lock(pipe_list_mutex_)            lock(pipe_list_mutex_)
  is_running_ = false               if !is_running_: break     ← checked here
  close all pipes in list           push pipe
  clear list                        unlock
  unlock                            WaitForClient(...)          ← safe: stop checked above
  server_thread_.Finalize()
```

Because `is_running_` is only set to `false` while holding `pipe_list_mutex_`,
and `ServerThread` checks it while holding the same mutex *before* calling
`WaitForClient`, the two sides are fully serialised.

### Handler lifetime fix (Bug #1)

Per-client lambda captures `handler_` and `base_name_` **by value**:

```cpp
auto handler_copy = handler_;
auto name_copy    = base_name_;
SpawnDetached([handler_copy, name_copy, p = std::move(pipe), id]() { ... });
```

If the `PipeServer` is destroyed while a client session is still running, the
captured copies keep the handler and name alive independently of `*this`.

### Per-server instance ID counter (Bug #3)

`instance_id_counter_` is a `std::atomic<uint32_t>` **member** (not `static`),
so multiple `PipeServer` instances each maintain their own monotonic sequence
starting at 1. A static counter would be shared across all instances in a
process.

---

## `core::PipeClient`

Auto-reconnecting client. `ClientThread` loops: wait for server, connect,
invoke handler, repeat (if handler returns `true`) or exit (if `false`).

```cpp
// Returns true → reconnect; false → exit the client loop.
using Handler = std::function<bool(Pipe&)>;
```

### Methods

```cpp
NODISCARD bool Start(std::string_view base_name,
                     Pipe::Type type,
                     base::Event* server_ready,   // nullptr = cross-process
                     Handler handler);
NODISCARD bool Stop();
NODISCARD bool IsRunning() const;
```

`~PipeClient()` calls `Stop()` automatically if still running.

### Usage — in-process

```cpp
core::PipeServer server;
server.Start("MyPipe", core::Pipe::Type::kDuplex, serverHandler);

core::PipeClient client;
client.Start("MyPipe", core::Pipe::Type::kDuplex,
             server.GetReadyEvent(),          // synchronise via ready event
             [](core::Pipe& pipe) -> bool {
                 // send / receive ...
                 return false;                // don't reconnect
             });

client.Stop();
server.Stop();
```

### Usage — cross-process

```cpp
core::PipeClient client;
client.Start("MyPipe", core::Pipe::Type::kDuplex,
             nullptr,                         // server in a separate process
             [](core::Pipe& pipe) -> bool {
                 // send / receive ...
                 return false;
             });

client.Stop();   // blocks until the handler thread exits
```

### Client loop (`ClientThread`) — step by step

```
loop while is_running_:
  1. if server_ready_event_ is set:
       Wait(100 ms)
       on timeout → continue  (re-check is_running_)
       if !is_running_:
         Re-signal event for other waiting clients
         break
  2. Lock start_mutex_:
       Re-check is_running_
       pipe_.emplace(base_name_, type_)
     Unlock
  3. pipe_->Connect(server_expected=false)
       on failure:
         if is_running_ and no ready event → sleep 100 ms (avoid busy loop)
         pipe_.reset(); continue
  4. reconnect = handler_(*pipe_)
  5. pipe_.reset()
  6. if !reconnect → break
```

### Ready-event protocol and cross-process behaviour (Bug #4)

`server_ready` may legitimately be `nullptr` in cross-process scenarios where
the `PipeServer` lives in a different executable. The `nullptr` check was
previously an assertion (which would crash); it is now a deliberate code path.

When `server_ready` is non-null (in-process):
- `PipeServer::ready_event_` is an **auto-reset** event, so it wakes exactly
  one waiting client per `WaitForClient` call.
- If `Stop()` fires while the client is waiting, the client re-signals the
  event (`server_ready_event_->Set()`) before breaking, allowing other blocked
  clients to drain cleanly.

When `server_ready` is `nullptr` (cross-process):
- The client attempts `Connect()` immediately; on failure it sleeps 100 ms
  and retries until either the server appears or `Stop()` is called.

---

## Data layout constraints

Because `Read<T>` / `Write<T>` use `memcpy`-level byte transfers, the type
`T` must satisfy `std::is_trivially_copyable`. Both server and client must
agree on the **same struct layout** (identical field order, sizes, and
padding). When communicating across processes built with different compilers or
options, use explicit fixed-width types (`uint32_t`, fixed-length `char[]`)
and avoid pointers or virtual tables.

Example from `demos/`:

```cpp
struct Request  { uint32_t id; char message[60]; };  // 64 bytes
struct Response { uint32_t id; char result[60];  };  // 64 bytes
```

---

## End-to-end example (cross-process echo)

**Server** (`pipe_server_demo.cc`):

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

// Block until Ctrl+C, then:
server.Stop();
```

**Client** (`pipe_client_demo.cc`):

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
            std::printf("Server replied: %s\n", resp.result);
        }
        return false;  // don't reconnect
    });

client.Stop();
```

---

## Known limitations

* **Sequential accept** — `PipeServer` listens on one pipe at a time. A second
  client attempting to connect during an active session will receive
  `ERROR_PIPE_BUSY` and must retry. (Windows `PIPE_UNLIMITED_INSTANCES` is set,
  but the accept loop does not pre-create multiple listening instances.)
* **Fixed-size messages** — `ReadBytes` reads exactly `size` bytes. There is no
  framing for variable-length payloads; callers must define their own protocol
  (e.g., a fixed header with a length field).
* **Windows only** — the implementation uses `CreateNamedPipeW`, `ConnectNamedPipe`,
  `CancelIoEx`, and other Win32 APIs exclusively.

### Methods

```cpp
bool Start(std::string_view base_name, Pipe::Direction,
           base::Event* server_ready,  // may be nullptr
           Handler handler);
bool Stop();
bool IsRunning() const;
```

### Client loop (`ClientThread`)

1. If `server_ready_event_` is non-null, wait on it for up to 100 ms.
   Loop back if timed out (keeps `Stop()` responsive).
2. Emplace a new `Pipe` in `pipe_` under `start_mutex_` (allows `Stop()` to
   find and cancel the pipe at any time).
3. Call `pipe_->Connect(/*server_expected=*/false)`.  On failure, sleep 100 ms
   if no ready event is present (avoids spinning) and retry.
4. Call `handler_(*pipe_)`.
5. Reset `pipe_`.  If the handler returned `true`, go to step 1; otherwise
   exit the loop.

---

## Running the demos

Build the project with CMake (Windows only).  Two executables are produced in
the `demos` folder:

| Executable | Description |
|------------|-------------|
| `pipe_server_demo` | Listens on `\\.\pipe\AegixDemo`, echoes every `Request` |
| `pipe_client_demo` | Connects to `\\.\pipe\AegixDemo`, sends 5 messages, prints replies |

```
# Console 1
pipe_server_demo.exe

# Console 2 (after the server prints "Listening")
pipe_client_demo.exe
```

Expected client output:

```
[Client] Connected to server!
[Client] Server replied [id=1]: Echo: Hello from client (msg 1)
[Client] Server replied [id=2]: Echo: Hello from client (msg 2)
[Client] Server replied [id=3]: Echo: Hello from client (msg 3)
[Client] Server replied [id=4]: Echo: Hello from client (msg 4)
[Client] Server replied [id=5]: Echo: Hello from client (msg 5)
[Client] Done. Disconnecting.
[Client] Exiting.
```

Press **Ctrl+C** in the server console to shut it down.
