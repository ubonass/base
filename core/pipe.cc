#include "pipe.h"

#include <atomic>
#include <chrono>
#include <memory>
#include <string>
#include <thread>

#include "base/checks.h"
#include "base/logging.h"
#include "base/units/time_delta.h"

namespace core {

namespace {

// Build the full UNC pipe path \\.\pipe\<base_name> from a narrow ASCII name.
std::wstring MakePipePath(std::string_view base_name) {
  std::wstring path = L"\\\\.\\pipe\\";
  // Pipe names are ASCII identifiers; widening character-by-character is safe.
  path.append(base_name.begin(), base_name.end());
  return path;
}

// Format a Win32 error code as a human-readable narrow string.
std::string FormatLastError(DWORD error_code) {
  char* buf = nullptr;
  DWORD len = ::FormatMessageA(
      FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_SYSTEM |
          FORMAT_MESSAGE_IGNORE_INSERTS,
      nullptr, error_code, 0, reinterpret_cast<char*>(&buf), 0, nullptr);
  if (len && buf) {
    std::string msg(buf, len);
    ::LocalFree(buf);
    while (!msg.empty() && (msg.back() == '\n' || msg.back() == '\r'))
      msg.pop_back();
    return msg;
  }
  return "error " + std::to_string(error_code);
}

// RAII wrapper that closes a Win32 HANDLE on scope exit.
class ScopedHandle {
 public:
  explicit ScopedHandle(HANDLE h) : h_(h) {}
  ~ScopedHandle() {
    if (h_ && h_ != INVALID_HANDLE_VALUE) {
      ::CloseHandle(h_);
    }
  }
  ScopedHandle(const ScopedHandle&) = delete;
  ScopedHandle& operator=(const ScopedHandle&) = delete;
  HANDLE get() const { return h_; }

 private:
  HANDLE h_;
};

// RAII helper that temporarily releases a Mutex, then reacquires it on
// destruction. Use inside a base::MutexLock scope to yield the lock during a
// blocking OS wait without losing RAII safety on early returns.
//
//   MutexLock guard(&lock_);
//   // ... set up I/O ...
//   { ScopedUnlock unlock(&lock_); ::WaitForSingleObject(ev, INFINITE); }
//   // lock_ is held again here
class ScopedUnlock {
 public:
  explicit ScopedUnlock(base::Mutex* mutex) : mutex_(mutex) {
    mutex_->Unlock();
  }
  ~ScopedUnlock() { mutex_->Lock(); }
  ScopedUnlock(const ScopedUnlock&) = delete;
  ScopedUnlock& operator=(const ScopedUnlock&) = delete;

 private:
  base::Mutex* mutex_;
};

}  // namespace

// ---------------------------------------------------------------------------
// Construction / destruction
// ---------------------------------------------------------------------------

Pipe::Pipe(uint32_t instance_id, std::string_view base_name, Type type)
    : instance_id_(instance_id),
      base_name_(base_name),
      pipe_path_(MakePipePath(base_name)),
      type_(type),
      write_event_(::CreateEvent(nullptr,
                                 /*bManualReset=*/FALSE,
                                 /*bInitialState=*/FALSE,
                                 nullptr)),
      read_event_(::CreateEvent(nullptr, FALSE, FALSE, nullptr)) {}

Pipe::~Pipe() {
  Close();

  if (write_event_) {
    ::CloseHandle(write_event_);
  }

  if (read_event_) {
    ::CloseHandle(read_event_);
  }

  if (notify_close) {
    notify_close(instance_id_);
  }

  notify_close = nullptr;
}

// ---------------------------------------------------------------------------
// Connection
// ---------------------------------------------------------------------------

bool Pipe::WaitForClient() {
  // ── Step 1: Guard entry ──────────────────────────────────────────────────
  // Acquire the internal mutex for the duration of this function (with the
  // exception of the blocking wait below where we release it intentionally).
  // CanConnect() returns true only when state_ is kNone, kPeerClosed,
  // or kClosed, i.e. the Pipe object is not already in use.  This prevents
  // two concurrent callers from both reaching CreateNamedPipeHandle().
  base::MutexLock guard(&lock_);
  if (!CanConnect()) {
    LOGE("Cannot wait for client: pipe [{}] is already in use", base_name_);
    return false;
  }

  // ── Step 2: Create the server-side named-pipe kernel object ─────────────
  // CreateNamedPipeW allocates a new pipe instance in the kernel under the
  // path \\.\pipe\<base_name>.  This is analogous to socket() + bind() +
  // listen() in TCP — the endpoint exists and is addressable, but no client
  // has connected yet.
  //
  // FILE_FLAG_OVERLAPPED is essential: without it every subsequent ReadFile /
  // WriteFile would block the calling thread and CancelIoEx would not work.
  // PIPE_TYPE_MESSAGE | PIPE_READMODE_MESSAGE forces message-boundary mode so
  // a single WriteFile on one end matches a single ReadFile on the other.
  // PIPE_UNLIMITED_INSTANCES allows the same pipe name to have many concurrent
  // server-side handles (one per accepted client in ServerThread).
  HANDLE pipe = CreateNamedPipeHandle();
  if (pipe == INVALID_HANDLE_VALUE) {
    LOGE("Failed to create named pipe [{}]: {}", base_name_,
         FormatLastError(::GetLastError()));
    return false;
  }

  // ── Step 3: Prepare a stack-local OVERLAPPED event ──────────────────────
  // We need an event handle to pass to ConnectNamedPipe so the pending
  // connection can be waited on and — crucially — cancelled via CancelIoEx.
  //
  // Why not reuse write_event_ / read_event_?  Those member events are reused
  // across Write/Read calls on established connections.  If we reused one here
  // and a previous call left it in a signalled state, WaitForSingleObject
  // below would return immediately with a spurious success.  A fresh
  // stack-local event is guaranteed to be unsignalled at entry and is
  // destroyed (via ScopedHandle) when WaitForClient returns, leaving no
  // residual state for the next call.
  ScopedHandle event_guard(::CreateEvent(nullptr, /*bManualReset=*/FALSE,
                                         /*bInitialState=*/FALSE, nullptr));
  if (!event_guard.get()) {
    LOGE("Failed to create overlapped event for pipe [{}]: {}", base_name_,
         FormatLastError(::GetLastError()));
    ::CloseHandle(pipe);
    return false;
  }
  OVERLAPPED ov = {};
  ov.hEvent = event_guard.get();

  // ── Step 4: Issue the async ConnectNamedPipe ─────────────────────────────
  // ConnectNamedPipe is the named-pipe equivalent of accept() in TCP.  With
  // an overlapped OVERLAPPED it returns immediately and completes later.
  //
  // Three possible outcomes (all treated as non-fatal here):
  //   ERROR_IO_PENDING     — normal async path: no client yet, we will wait.
  //   ERROR_PIPE_CONNECTED — a client connected in the tiny window between
  //                          CreateNamedPipeW (step 2) and this call.  The
  //                          connection is already established; skip the wait.
  //   anything else        — genuine failure; close the handle and bail out.
  BOOL ok = ::ConnectNamedPipe(pipe, &ov);
  DWORD error = ::GetLastError();
  bool pending = (ok == FALSE && error == ERROR_IO_PENDING);
  bool already_connected = (ok == FALSE && error == ERROR_PIPE_CONNECTED);

  if (!ok && !pending && !already_connected) {
    LOGE("Failed to listen on pipe [{}]: {}", base_name_,
         FormatLastError(error));
    ::CloseHandle(pipe);
    return false;
  }

  // ── Step 5: Publish the handle before blocking ───────────────────────────
  // Assign handle_ *before* entering the wait so that if Close() is called
  // from another thread it can reach the handle via CancelIoEx(handle_, ...).
  // If we assigned it after the wait we would have a race: Close() might run
  // first and find INVALID_HANDLE_VALUE, then we would block forever on a
  // handle that nothing can cancel.
  handle_ = pipe;

  // ── Step 6: Signal ready and block (normal async path only) ──────────────
  // Fast path: a client connected between CreateNamedPipeW and
  // ConnectNamedPipe; the connection is already established — skip the wait
  // entirely.
  if (already_connected) {
    state_ = State::kConnected;
    return true;
  }

  // Notify an in-process PipeClient that the server-side handle now exists
  // and ConnectNamedPipe has been issued.  The client can now safely call
  // Connect() (CreateFileW) — the kernel endpoint is visible.  Firing this
  // signal *before* the blocking wait (not after) is the right moment:
  //   • handle_ is already assigned (step 5), so the client's CreateFileW
  //     will find the pipe and succeed without any retry.
  //   • If we fired it after the wait, the client would have no signal to
  //     wait on and would fall back to the 100 ms polling loop.
  state_ = State::kListening;

  // ── Step 6a: Release lock_ and block on the overlapped event ─────────────
  // At this point pending is always true: already_connected exited early above,
  // and any other ConnectNamedPipe error exited early in step 4.
  // With an overlapped handle, ERROR_IO_PENDING is the only remaining outcome.
  //
  // We MUST release lock_ here.  If we held it while blocking, Close()
  // (which also tries to acquire lock_) would deadlock: it cannot enter to
  // call CancelIoEx, so the wait would never complete.
  //
  // The INFINITE timeout is intentional: the only two exit paths are a client
  // connecting (kernel signals the event) or Close() calling CancelIoEx
  // (completes the overlapped op with ERROR_OPERATION_ABORTED).
  {
    ScopedUnlock unlock(&lock_);
    ::WaitForSingleObject(event_guard.get(), INFINITE);
  }

  // ── Step 6b: Retrieve the overlapped result ───────────────────────────────
  // The event is already signalled so GetOverlappedResult returns immediately.
  DWORD unused = 0;
  ok = ::GetOverlappedResult(handle_, &ov, &unused, FALSE);
  error = ::GetLastError();

  // Close() called CancelIoEx while we were blocked — clean up and return
  // false so ServerThread can check is_running_ and exit.
  // State goes back to kNone (not kPeerClosed): the handle is still
  // open and will be closed by the Close() caller; we no longer own it.
  if (!ok && error == ERROR_OPERATION_ABORTED) {
    LOGD("Pipe [{}] stopped waiting for client: Close() was called",
         base_name_);
    state_ = State::kNone;
    return false;
  }
  if (!ok) {
    LOGE("Unexpected error waiting for client on pipe [{}]: {}", base_name_,
         FormatLastError(error));
    MarkDisconnected();
    return false;
  }

  // ── Step 7: Connection established ───────────────────────────────────────
  // A client has completed the handshake; the pipe is ready for Read / Write.
  state_ = State::kConnected;
  return true;
}

bool Pipe::Connect(bool server_expected) {
  base::MutexLock guard(&lock_);
  if (!CanConnect()) {
    LOGE("Cannot connect: pipe [{}] is already in use", base_name_);
    return false;
  }

  HANDLE opened = INVALID_HANDLE_VALUE;
  while (true) {
    opened = OpenNamedPipeHandle();
    if (opened != INVALID_HANDLE_VALUE) {
      break;
    }

    DWORD error = ::GetLastError();
    if (error != ERROR_PIPE_BUSY) {
      // Always surface the actual OS error: LOGE when the server is expected to
      // be running, LOGD during cross-process retry loops so the caller can see
      // *why* the connection is failing without spamming at error level.
      if (server_expected) {
        LOGE("Failed to connect to pipe [{}]: {}", base_name_,
             FormatLastError(error));
      } else {
        LOGD("Failed to connect to pipe [{}]: {}", base_name_,
             FormatLastError(error));
      }
      return false;
    }

    LOGW("Pipe [{}] is busy, retrying...", base_name_);
    if (!::WaitNamedPipeW(pipe_path_.c_str(), 100)) {
      if (server_expected) {
        LOGE("Timed out waiting for pipe [{}] to become available", base_name_);
      } else {
        LOGD("Timed out waiting for pipe [{}] to become available", base_name_);
      }
      return false;
    }
  }

  handle_ = opened;
  state_ = State::kConnected;
  return true;
}

// ---------------------------------------------------------------------------
// Write
// ---------------------------------------------------------------------------

bool Pipe::WriteBytes(const void* data, size_t size) {
  base::MutexLock guard(&lock_);
  if (state_ != State::kConnected) {
    LOGE("Cannot write to pipe [{}]: not connected", base_name_);
    return false;
  }

  state_ = State::kWriting;
  OVERLAPPED ov = {};
  ov.hEvent = write_event_;

  BOOL ok = ::WriteFile(handle_, data, static_cast<DWORD>(size), nullptr, &ov);
  DWORD error = ::GetLastError();
  bool pending = (ok == FALSE && error == ERROR_IO_PENDING);

  if (!ok && !pending) {
    LOGE("Failed to write to pipe [{}]: {}", base_name_,
         FormatLastError(error));
    MarkDisconnected();
    return false;
  }

  return FinishOverlapped(pending, write_event_, ov, static_cast<DWORD>(size),
                          0, "Write");
}

// ---------------------------------------------------------------------------
// Read
// ---------------------------------------------------------------------------

bool Pipe::ReadBytes(void* buffer, size_t size, int timeout_ms) {
  base::MutexLock guard(&lock_);
  if (state_ != State::kConnected) {
    LOGE("Cannot read from pipe [{}]: not connected", base_name_);
    return false;
  }

  state_ = State::kReading;
  OVERLAPPED ov = {};
  ov.hEvent = read_event_;

  BOOL ok = ::ReadFile(handle_, buffer, static_cast<DWORD>(size), nullptr, &ov);
  DWORD error = ::GetLastError();
  bool pending = (ok == FALSE && error == ERROR_IO_PENDING);

  if (!ok && !pending) {
    LOGE("Failed to read from pipe [{}]: {}", base_name_,
         FormatLastError(error));
    MarkDisconnected();
    return false;
  }

  return FinishOverlapped(pending, read_event_, ov, static_cast<DWORD>(size),
                          timeout_ms, "Read");
}

// ---------------------------------------------------------------------------
// Close
// ---------------------------------------------------------------------------

void Pipe::Close() {
  base::MutexLock guard(&lock_);
  if (handle_ == INVALID_HANDLE_VALUE) {
    return;
  }

  // Cancel any pending overlapped I/O on the handle.
  ::CancelIoEx(handle_, nullptr);

  // Spin until any in-progress WaitForClient/WriteBytes/ReadBytes unblocks and
  // updates state_. Each of those methods uses ScopedUnlock while
  // waiting, so this loop makes forward progress.
  while (state_ == State::kListening || state_ == State::kWriting ||
         state_ == State::kReading) {
    ScopedUnlock unlock(&lock_);
    std::this_thread::yield();
  }

  ::CloseHandle(handle_);
  handle_ = INVALID_HANDLE_VALUE;
  state_ = State::kClosed;
}

// ---------------------------------------------------------------------------
// Private helpers
// ---------------------------------------------------------------------------

void Pipe::MarkDisconnected() {
  // Caller must hold lock_.
  ::CloseHandle(handle_);
  handle_ = INVALID_HANDLE_VALUE;
  state_ = State::kPeerClosed;
}

bool Pipe::FinishOverlapped(bool pending,
                            HANDLE event,
                            OVERLAPPED& ov,
                            DWORD expected_bytes,
                            int timeout_ms,
                            std::string_view op) {
  // Caller holds lock_; release it while waiting so Close() can proceed.
  if (pending) {
    if (timeout_ms > 0) {
      DWORD wait;
      {
        ScopedUnlock unlock(&lock_);
        wait = ::WaitForSingleObject(event, static_cast<DWORD>(timeout_ms));
      }
      if (wait != WAIT_OBJECT_0) {
        LOGE("{} on pipe [{}] timed out", op, base_name_);
        // Cancel the pending I/O so the kernel writes the completion status
        // into `ov` before we return and the stack frame is freed.  Without
        // this, the OS may write to `ov` after the caller's stack is gone.
        ::CancelIoEx(handle_, &ov);
        {
          ScopedUnlock unlock(&lock_);
          ::WaitForSingleObject(event, INFINITE);
        }
        MarkDisconnected();
        return false;
      }
    } else {
      ScopedUnlock unlock(&lock_);
      ::WaitForSingleObject(event, INFINITE);
    }
  }

  DWORD bytes = 0;
  BOOL ok = ::GetOverlappedResult(handle_, &ov, &bytes, FALSE);
  DWORD error = ::GetLastError();

  if (!ok && error == ERROR_OPERATION_ABORTED) {
    LOGD("{} on pipe [{}] was cancelled", op, base_name_);
    state_ = State::kConnected;
    return false;
  }
  if (!ok) {
    LOGE("{} on pipe [{}] failed: {}", op, base_name_, FormatLastError(error));
    MarkDisconnected();
    return false;
  }
  if (bytes != expected_bytes) {
    LOGE("{} on pipe [{}]: transferred {} of {} bytes", op, base_name_, bytes,
         expected_bytes);
    MarkDisconnected();
    return false;
  }

  state_ = State::kConnected;
  return true;
}

HANDLE Pipe::CreateNamedPipeHandle() const {
  DWORD open_mode = FILE_FLAG_OVERLAPPED;
  switch (type_) {
    case Type::kInbound:
      open_mode |= PIPE_ACCESS_INBOUND;
      break;
    case Type::kOutbound:
      open_mode |= PIPE_ACCESS_OUTBOUND;
      break;
    case Type::kDuplex:
      open_mode |= PIPE_ACCESS_DUPLEX;
      break;
  }
  return ::CreateNamedPipeW(
      pipe_path_.c_str(), open_mode,
      PIPE_TYPE_MESSAGE | PIPE_READMODE_MESSAGE | PIPE_WAIT,
      PIPE_UNLIMITED_INSTANCES, 0, 0, 0, nullptr);
}

HANDLE Pipe::OpenNamedPipeHandle() const {
  // Access flags are from the client's perspective (inverse of the server).
  DWORD access = 0;
  switch (type_) {
    case Type::kInbound:
      access = GENERIC_WRITE;  // Server reads → client writes.
      break;
    case Type::kOutbound:
      access = GENERIC_READ;  // Server writes → client reads.
      break;
    case Type::kDuplex:
      access = GENERIC_READ | GENERIC_WRITE;
      break;
  }
  return ::CreateFileW(pipe_path_.c_str(), access,
                       FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr,
                       OPEN_EXISTING, FILE_FLAG_OVERLAPPED, nullptr);
}

// ---------------------------------------------------------------------------
// PipeServer
// ---------------------------------------------------------------------------

PipeServer::~PipeServer() {
  if (is_running_) {
    if (!Stop()) {
      LOGE("PipeServer [{}] failed to stop on destruction", base_name_);
    }
  }
}

bool PipeServer::Start(std::string_view base_name,
                       Pipe::Type type,
                       ClientHandler handler) {
  base::MutexLock guard(&start_mutex_);
  R_ECHECK(handler != nullptr, false) << "PipeServer::Start: handler is null";
  R_ECHECK(!is_running_, false) << "PipeServer::Start: already running";
  base_name_ = base_name;
  type_ = type;
  handler_ = std::move(handler);
  is_running_ = true;
  server_thread_ = base::PlatformThread::SpawnJoinable(
      [this]() mutable { ServerThread(); }, base_name_);
  return true;
}

bool PipeServer::Stop() {
  R_ECHECK(is_running_, false) << "PipeServer::Stop: not running";
  // Set is_running_ under pipe_list_mutex_ so ServerThread's inner lock check
  // and Stop()'s pipe closing are fully serialized.
  {
    base::MutexLock guard(&registry_->mutex);
    is_running_ = false;
    for (auto& [id, weak_pipe] : registry_->pipes) {
      if (auto pipe = weak_pipe.lock()) {
        // Clear the callback so ~Pipe() skips it after Stop() returns.
        // This is safe: we hold a shared_ptr so the destructor cannot run
        // concurrently, and the registry shared_ptr keeps the state alive
        // even if PipeServer is destroyed before the lambda fires.
        pipe->notify_close = nullptr;
        pipe->Close();
      }
    }
    registry_->pipes.clear();
  }
  server_thread_.Finalize();
  return true;
}

void PipeServer::ServerThread() {
  LOGI("PipeServer [{}] started", base_name_);

  while (is_running_) {
    uint32_t id = instance_id_counter_.fetch_add(1) + 1;
    auto pipe = std::make_shared<Pipe>(id, base_name_, type_);
    // When the Pipe is destroyed (handler thread exits), erase its entry from
    // pipe_list_ immediately so Stop() never sees stale weak_ptrs.
    {
      base::MutexLock guard(&registry_->mutex);
      // Double-check under the same lock that guards Stop().  If Stop() already
      // ran, do not call WaitForClient — that would open a new pipe handle that
      // nobody can cancel, hanging Finalize().
      if (!is_running_) {
        break;
      }
      registry_->pipes.emplace(id, pipe);
    }

    // Capture registry_ by value (shared_ptr copy), not `this`, so the
    // callback is safe even if PipeServer is destroyed before ~Pipe() runs.
    pipe->notify_close = [registry = registry_](uint32_t instance_id) {
      base::MutexLock guard(&registry->mutex);
      registry->pipes.erase(instance_id);
      LOGI( "Try erase {} pipe from registry", instance_id);
    };

    if (!pipe->WaitForClient()) {
      if (is_running_) {
        LOGE("PipeServer [{}]: failed to accept client", base_name_);
      } else {
        LOGD("PipeServer [{}]: accept interrupted by Stop()", base_name_);
      }
      continue;
    }

    std::string thread_name = base_name_ + "_instance_" + std::to_string(id);

    // Bug fix #1: capture handler_ and base_name_ by value so the detached
    // thread does not access *this after PipeServer may be destroyed.
    auto handler_copy = handler_;
    auto name_copy = base_name_;
    base::PlatformThread::SpawnDetached(
        [handler_copy, name_copy, p = std::move(pipe), id]() mutable {
          LOGI("PipeServer [{}] instance {} connected", name_copy, id);
          handler_copy(*p, id);
        },
        thread_name);
  }

  LOGD("PipeServer [{}] stopped", base_name_);
}

// ---------------------------------------------------------------------------
// PipeClient
// ---------------------------------------------------------------------------

PipeClient::~PipeClient() {
  if (is_running_) {
    if (!Stop()) {
      LOGE("PipeClient [{}] failed to stop on destruction", base_name_);
    }
  }
}

bool PipeClient::Start(std::string_view base_name,
                       Pipe::Type type,
                       Handler handler) {
  base::MutexLock guard(&start_mutex_);
  R_ECHECK(handler != nullptr, false) << "PipeClient::Start: handler is null";
  R_ECHECK(!is_running_, false) << "PipeClient::Start: already running";
  base_name_ = base_name;
  type_ = type;
  handler_ = std::move(handler);
  is_running_ = true;
  client_thread_ = base::PlatformThread::SpawnJoinable(
      [this]() mutable { ClientThread(); }, base_name_);
  return true;
}

bool PipeClient::Stop() {
  R_ECHECK(is_running_, false) << "PipeClient::Stop: not running";
  is_running_ = false;
  {
    base::MutexLock guard(&start_mutex_);
    if (pipe_) {
      pipe_->Close();
    }
  }
  client_thread_.Finalize();
  return true;
}

void PipeClient::ClientThread() {
  LOGI("PipeClient [{}] started", base_name_);

  while (is_running_) {
    {
      base::MutexLock guard(&start_mutex_);
      if (!is_running_) {
        break;
      }
      pipe_.emplace(0u, base_name_, type_);
    }

    if (!pipe_->Connect(/*server_expected=*/false)) {
      if (is_running_) {
        LOGD("PipeClient [{}]: failed to connect, will retry", base_name_);
        // Without a ready event to pace connection attempts, add a short sleep
        // to avoid spinning at 100% CPU while the server is not yet available.
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
      } else {
        LOGD("PipeClient [{}]: connect interrupted by Stop()", base_name_);
      }
      pipe_.reset();
      continue;
    }

    LOGD("PipeClient [{}]: connected", base_name_);
    bool reconnect = handler_(*pipe_);
    pipe_.reset();
    if (!reconnect) {
      break;
    }
  }

  pipe_.reset();
  LOGD("PipeClient [{}] stopped", base_name_);
}

}  // namespace core
