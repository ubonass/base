# Pipe Module

Windows named-pipe IPC for the Aegix project.  The module lives in
`core/pipe.h` and `core/pipe.cc` and provides three classes:

| Class | Role |
|-------|------|
| `core::Pipe` | Low-level handle wrapper — overlapped I/O, typed read/write |
| `core::PipeServer` | Accept loop — spawns a handler thread per client |
| `core::PipeClient` | Auto-reconnecting client loop |

---

## `core::Pipe`

A single named-pipe endpoint with overlapped (async) I/O.

### Direction

```cpp
enum class Direction : uint8_t {
    kRecvOnly,       // server reads, client writes
    kSendOnly,       // server writes, client reads
    kBidirectional,  // both sides read and write
};
```

### Lifecycle

```
kUninitialized ──WaitForClient──► kListening ──client connects──► kConnected
kUninitialized ──Connect──────────────────────────────────────► kConnected
kConnected     ──WriteBytes──► kWriting ──done──► kConnected
kConnected     ──ReadBytes───► kReading ──done──► kConnected
any            ──peer closes──────────────────────────────────► kPeerClosed
any            ──Close()──────────────────────────────────────► kClosed
```

`kPeerClosed` and `kClosed` both satisfy `CanConnect()`, so the same `Pipe`
object can be reused for a new connection after the previous one ends.

### Key methods

```cpp
// Server side: create the named-pipe handle and block until a client connects.
// Calls ready_signal->Set() (if non-null) once the pipe is listening — useful
// for in-process synchronisation between PipeServer and PipeClient.
bool WaitForClient(base::Event* ready_signal = nullptr);

// Client side: open the named-pipe handle (CreateFileW). Retries on
// ERROR_PIPE_BUSY. Returns false immediately if the server is not listening.
bool Connect(bool server_expected = true);

// Cancel all pending I/O and close the handle. Thread-safe: may be called
// from any thread while WaitForClient / WriteBytes / ReadBytes is blocking.
void Close();

// Typed helpers (T must be trivially copyable):
template <typename T> bool Write(const T& value);
template <typename T> bool Read(T* out, int timeout_ms = 0);

// Raw helpers:
bool WriteBytes(const void* data, size_t size);
bool ReadBytes(void* buffer, size_t size, int timeout_ms = 0);
```

### Thread-safety

All public methods are guarded by an internal `base::Mutex`.  `Close()` is
safe to call from a different thread while a blocking I/O operation is in
progress — it calls `CancelIoEx` then spins until the blocked method updates
the state and releases the lock.

Concurrent calls to **the same** I/O method (e.g. two simultaneous `Write`
calls) are not supported.

### Implementation notes

* `WriteBytes` / `ReadBytes` both issue an overlapped request and delegate
  completion to the private `FinishOverlapped` helper, which releases
  `lock_` while waiting so `Close()` can cancel from another thread.
* `write_event_` and `read_event_` are raw `HANDLE` objects (auto-reset,
  created once in the constructor) because `OVERLAPPED.hEvent` requires a
  raw handle; `base::Event`'s internal handle is private.
* `WaitForClient` uses a stack-local overlapped event so each listening
  instance gets its own cancellable wait handle.

---

## `core::PipeServer`

Accepts multiple clients sequentially, dispatching each to a detached thread
via a `ClientHandler` callback.

```cpp
using ClientHandler = std::function<void(Pipe&, uint32_t instance_id)>;
```

### Usage

```cpp
core::PipeServer server;

server.Start("MyPipe", core::Pipe::Direction::kBidirectional,
    [](core::Pipe& pipe, uint32_t id) {
        // Runs on a dedicated thread for each connected client.
        MyRequest req{};
        while (pipe.Read(&req)) {
            MyResponse resp = Process(req);
            if (!pipe.Write(resp)) break;
        }
    });

// ... later, from any thread:
server.Stop();
```

### Methods

```cpp
bool Start(std::string_view base_name, Pipe::Direction, ClientHandler);
bool Stop();
bool IsRunning() const;
base::Event* GetReadyEvent();   // pass to PipeClient::Start for in-process use
```

### Accept loop (`ServerThread`)

1. Allocate a `shared_ptr<Pipe>` and push it into `pipe_list_` (under
   `pipe_list_mutex_`).
2. Call `pipe->WaitForClient(&ready_event_)`.  `ready_event_` is an auto-reset
   `base::Event`; it is `Set()` once the pipe enters the listening state so
   an in-process `PipeClient` knows when to attempt `Connect()`.
3. On success, spawn a detached `PlatformThread` that calls `handler(*pipe, id)`
   where `id` is from a per-instance monotonic counter.
4. Loop back to step 1.

### `Stop()` and the stop race (Bug #2 fix)

`Stop()` and `ServerThread` share `pipe_list_mutex_`:

* `Stop()` acquires the mutex, sets `is_running_ = false`, closes all live
  pipes, and clears the list.
* `ServerThread` checks `is_running_` **inside** the same mutex after pushing
  the new pipe but **before** calling `WaitForClient`.  This prevents the
  scenario where `Stop()` clears the list and the server thread then opens a
  pipe that nothing can cancel.

### Handler thread safety (Bug #1 fix)

The detached per-client lambda captures `handler_` and `base_name_` **by
value**, not by `this`.  This ensures the lambda remains valid even if the
`PipeServer` is destroyed before the client finishes.

---

## `core::PipeClient`

Auto-reconnecting client that wraps the connect-handle-reconnect loop.

```cpp
using Handler = std::function<bool(Pipe&)>;
// Returns true to reconnect after the call, false to exit.
```

### Usage — in-process (server and client in the same executable)

```cpp
core::PipeServer server;
server.Start("MyPipe", core::Pipe::Direction::kBidirectional, serverHandler);

core::PipeClient client;
client.Start("MyPipe", core::Pipe::Direction::kBidirectional,
             server.GetReadyEvent(),   // wait for the pipe to be listening
             [](core::Pipe& pipe) -> bool {
                 // send / receive ...
                 return false;  // don't reconnect
             });

client.Stop();
server.Stop();
```

### Usage — cross-process (server in a separate executable)

Pass `nullptr` for `server_ready`.  The client will retry `Connect()` with a
100 ms back-off until the server is available.

```cpp
core::PipeClient client;
client.Start("MyPipe", core::Pipe::Direction::kBidirectional,
             nullptr,          // no in-process ready event
             [](core::Pipe& pipe) -> bool {
                 // send / receive ...
                 return false;
             });

client.Stop();   // blocks until the handler thread exits
```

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
