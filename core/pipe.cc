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
    if (h_)
      ::CloseHandle(h_);
  }
  ScopedHandle(const ScopedHandle&) = delete;
  ScopedHandle& operator=(const ScopedHandle&) = delete;
  HANDLE get() const { return h_; }

 private:
  HANDLE h_;
};

}  // namespace

// ---------------------------------------------------------------------------
// Construction / destruction
// ---------------------------------------------------------------------------

Pipe::Pipe(std::string_view base_name, Direction direction)
    : base_name_(base_name),
      pipe_path_(MakePipePath(base_name)),
      direction_(direction),
      write_event_(::CreateEvent(nullptr,
                                 /*bManualReset=*/FALSE,
                                 /*bInitialState=*/FALSE,
                                 nullptr)),
      read_event_(::CreateEvent(nullptr, FALSE, FALSE, nullptr)) {}

Pipe::~Pipe() {
  Close();
  if (write_event_)
    ::CloseHandle(write_event_);
  if (read_event_)
    ::CloseHandle(read_event_);
}

// ---------------------------------------------------------------------------
// Connection
// ---------------------------------------------------------------------------

bool Pipe::WaitForClient(base::Event* ready_signal) {
  base::MutexLock guard(&lock_);
  if (!CanConnect()) {
    LOGE("Cannot wait for client: pipe [{}] is already in use", base_name_);
    return false;
  }

  HANDLE pipe = CreateNamedPipeHandle();
  if (pipe == INVALID_HANDLE_VALUE) {
    LOGE("Failed to create named pipe [{}]: {}", base_name_,
         FormatLastError(::GetLastError()));
    return false;
  }

  // Use a local overlapped event so Close() can cancel ConnectNamedPipe via
  // CancelIoEx while we are blocked in WaitForSingleObject below.
  ScopedHandle event_guard(::CreateEvent(nullptr, /*bManualReset=*/FALSE,
                                         /*bInitialState=*/FALSE, nullptr));
  OVERLAPPED ov = {};
  ov.hEvent = event_guard.get();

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

  handle_ = pipe;

  if (!already_connected) {
    if (ready_signal != nullptr) {
      ready_signal->Set();
    }
    state_ = State::kListening;

    if (pending) {
      // Release lock_ so Close() can call CancelIoEx from another thread.
      {
        base::ScopedUnlock unlock(&lock_);
        ::WaitForSingleObject(event_guard.get(), INFINITE);
      }

      DWORD unused = 0;
      ok = ::GetOverlappedResult(handle_, &ov, &unused, FALSE);
      error = ::GetLastError();

      if (!ok && error == ERROR_OPERATION_ABORTED) {
        LOGD("Pipe [{}] stopped waiting for client: Close() was called",
             base_name_);
        state_ = State::kUninitialized;
        return false;
      }
      if (!ok) {
        LOGE("Unexpected error waiting for client on pipe [{}]: {}", base_name_,
             FormatLastError(error));
        MarkDisconnected();
        return false;
      }
    }
  }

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
  if (handle_ == INVALID_HANDLE_VALUE)
    return;

  // Cancel any pending overlapped I/O on the handle.
  ::CancelIoEx(handle_, nullptr);

  // Spin until any in-progress WaitForClient/WriteBytes/ReadBytes unblocks and
  // updates state_. Each of those methods uses base::ScopedUnlock while
  // waiting, so this loop makes forward progress.
  while (state_ == State::kListening || state_ == State::kWriting ||
         state_ == State::kReading) {
    base::ScopedUnlock unlock(&lock_);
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
        base::ScopedUnlock unlock(&lock_);
        wait = ::WaitForSingleObject(event, static_cast<DWORD>(timeout_ms));
      }
      if (wait != WAIT_OBJECT_0) {
        LOGE("{} on pipe [{}] timed out", op, base_name_);
        MarkDisconnected();
        return false;
      }
    } else {
      base::ScopedUnlock unlock(&lock_);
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
  switch (direction_) {
    case Direction::kRecvOnly:
      open_mode |= PIPE_ACCESS_INBOUND;
      break;
    case Direction::kSendOnly:
      open_mode |= PIPE_ACCESS_OUTBOUND;
      break;
    case Direction::kBidirectional:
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
  switch (direction_) {
    case Direction::kRecvOnly:
      access = GENERIC_WRITE;  // Server reads → client writes.
      break;
    case Direction::kSendOnly:
      access = GENERIC_READ;  // Server writes → client reads.
      break;
    case Direction::kBidirectional:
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
                       Pipe::Direction direction,
                       ClientHandler handler) {
  base::MutexLock guard(&start_mutex_);
  R_ECHECK(handler != nullptr, false) << "PipeServer::Start: handler is null";
  R_ECHECK(!is_running_, false) << "PipeServer::Start: already running";
  base_name_ = base_name;
  direction_ = direction;
  handler_ = std::move(handler);
  is_running_ = true;
  server_thread_ = base::PlatformThread::SpawnJoinable(
      [this]() mutable { ServerThread(); }, base_name_);
  return true;
}

bool PipeServer::Stop() {
  R_ECHECK(is_running_, false) << "PipeServer::Stop: not running";
  // Bug fix #2: set is_running_ under pipe_list_mutex_ so ServerThread's
  // inner lock check and Stop()'s pipe closing are fully serialised.
  {
    base::MutexLock guard(&pipe_list_mutex_);
    is_running_ = false;
    for (auto& weak_pipe : pipe_list_) {
      if (auto pipe = weak_pipe.lock()) {
        pipe->Close();
      }
    }
    pipe_list_.clear();
  }
  server_thread_.Finalize();
  return true;
}

void PipeServer::ServerThread() {
  LOGI("PipeServer [{}] started", base_name_);

  while (is_running_) {
    auto pipe = std::make_shared<Pipe>(base_name_, direction_);
    {
      base::MutexLock guard(&pipe_list_mutex_);
      // Bug fix #2: double-check under the same lock that guards Stop().
      // If Stop() already ran, do not call WaitForClient — that would open a
      // new pipe handle that nobody can cancel, hanging Finalize().
      if (!is_running_) {
        break;
      }
      // Prune expired weak_ptrs so the list doesn't grow unboundedly.
      pipe_list_.erase(std::remove_if(pipe_list_.begin(), pipe_list_.end(),
                                      [](const std::weak_ptr<Pipe>& p) {
                                        return p.expired();
                                      }),
                       pipe_list_.end());
      pipe_list_.push_back(pipe);
    }

    if (!pipe->WaitForClient(&ready_event_)) {
      if (is_running_) {
        LOGE("PipeServer [{}]: failed to accept client", base_name_);
      } else {
        LOGD("PipeServer [{}]: accept interrupted by Stop()", base_name_);
      }
      continue;
    }

    // Bug fix #3: use a member counter instead of a static so each PipeServer
    // instance has its own monotonic sequence.
    uint32_t id = instance_id_counter_.fetch_add(1) + 1;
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
                       Pipe::Direction direction,
                       base::Event* server_ready,
                       Handler handler) {
  base::MutexLock guard(&start_mutex_);
  // Bug fix #4: server_ready may legitimately be nullptr for cross-process
  // use where no PipeServer lives in this process.
  R_ECHECK(handler != nullptr, false) << "PipeClient::Start: handler is null";
  R_ECHECK(!is_running_, false) << "PipeClient::Start: already running";
  base_name_ = base_name;
  direction_ = direction;
  server_ready_event_ = server_ready;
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
    if (server_ready_event_) {
      // Poll the server-ready event with a short timeout so Stop() is detected
      // promptly even while waiting for the server.
      if (!server_ready_event_->Wait(base::TimeDelta::Millis(100))) {
        continue;  // timeout — re-check is_running_
      }
      if (!is_running_) {
        // Re-signal so another waiting client can pick it up.
        server_ready_event_->Set();
        break;
      }
    }

    {
      base::MutexLock guard(&start_mutex_);
      if (!is_running_) {
        break;
      }
      pipe_.emplace(base_name_, direction_);
    }

    if (!pipe_->Connect(/*server_expected=*/false)) {
      if (is_running_) {
        LOGD("PipeClient [{}]: failed to connect, will retry", base_name_);
        // Without a ready event to pace connection attempts, add a short sleep
        // to avoid spinning at 100% CPU while the server is not yet available.
        if (!server_ready_event_) {
          std::this_thread::sleep_for(std::chrono::milliseconds(100));
        }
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
