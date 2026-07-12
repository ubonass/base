#include "event_loop_win.h"

#include "checks.h"

namespace base {

#define WSA_WAKEUP_EVENT 0
#define WSA_TIMER_EVENT 1
#define WSA_SOCKET_EVENT 2

namespace {

inline long MaskToNetworkEvents(SocketEventMask mask) {
  long result = 0;
  if (mask & kSocketEventReadable)
    result |= FD_READ | FD_ACCEPT;
  if (mask & kSocketEventWritable)
    result |= FD_WRITE;
  if (mask & kSocketEventError)
    result |= FD_CLOSE | FD_OOB;
  return result;
}

}  // namespace

// ---------------------------------------------------------------------------
// Construction / destruction
// ---------------------------------------------------------------------------

EventLoopWin::EventLoopWin(bool enable_high_resolution_timer)
    : wakeup_ev_(::WSACreateEvent()),
      socket_ev_(::WSACreateEvent()),
      high_resolution_timer_(enable_high_resolution_timer),
      stop_(false),
      attached_(false) {
  DCHECK(wakeup_ev_ != WSA_INVALID_EVENT)
      << "Failed to create wakeup_ev: " << WSAGetLastError();

  DCHECK(socket_ev_ != WSA_INVALID_EVENT)
      << "Failed to create socket_ev: " << WSAGetLastError();
}

EventLoopWin::~EventLoopWin() {
  ::WSACloseEvent(wakeup_ev_);
  ::WSACloseEvent(socket_ev_);
}

// ---------------------------------------------------------------------------
// Socket registration
// ---------------------------------------------------------------------------

bool EventLoopWin::RegisterSocket(SocketFd fd,
                                  SocketEventMask events,
                                  SocketEventListener* listener) {
  CHECK(IsCurrent());

  if (registered_sockets_.count(fd))
    return false;
  if (::WSAEventSelect(fd, socket_ev_, MaskToNetworkEvents(events)) ==
      SOCKET_ERROR) {
    return false;
  }
  registered_sockets_[fd] = {events, listener, /*artificial_events=*/0};
  return true;
}

bool EventLoopWin::UnregisterSocket(SocketFd fd) {
  CHECK(IsCurrent());
  auto it = registered_sockets_.find(fd);
  if (it == registered_sockets_.end())
    return false;
  ::WSAEventSelect(fd, socket_ev_, 0);  // deassociate
  registered_sockets_.erase(it);
  return true;
}

bool EventLoopWin::RearmSocket(SocketFd fd, SocketEventMask events) {
  CHECK(IsCurrent());
  auto it = registered_sockets_.find(fd);
  if (it == registered_sockets_.end())
    return false;
  it->second.events |= events;
  return ::WSAEventSelect(fd, socket_ev_,
                          MaskToNetworkEvents(it->second.events)) !=
         SOCKET_ERROR;
}

bool EventLoopWin::ArtificiallyNotifyEvent(SocketFd fd,
                                           SocketEventMask events) {
  CHECK(IsCurrent());
  auto it = registered_sockets_.find(fd);
  if (it == registered_sockets_.end())
    return false;
  it->second.artificial_events |= events;
  has_artificial_events_pending_ = true;
  WakeUp();
  return true;
}

// ---------------------------------------------------------------------------
// Main event loop
// ---------------------------------------------------------------------------

void EventLoopWin::RunEventLoopOnce(TimeDelta default_timeout) {
  DWORD timeout_ms =
      default_timeout.IsPlusInfinity()
          ? kForeverMs
          : static_cast<DWORD>(
                default_timeout.RoundUpTo(TimeDelta::Millis(1)).ms());

  // Fixed-size array: no heap allocation per call.
  // Indices must match the WSA_*_EVENT macros defined above.
  const std::array<WSAEVENT, 3> events = {
      wakeup_ev_,  // [0] WSA_WAKEUP_EVENT
      high_resolution_timer_.IsValid()
          ? high_resolution_timer_.handle()
          : *timer_ev_.event_for_wait(),  // [1] WSA_TIMER_EVENT
      socket_ev_,                         // [2] WSA_SOCKET_EVENT
  };

  DWORD wait_result =
      ::WSAWaitForMultipleEvents(static_cast<DWORD>(events.size()),
                                 events.data(), FALSE, timeout_ms, FALSE);

  if (IsQuitting()) {
    LOGI(
        "Event loop is quitting; ignoring events and exiting "
        "RunEventLoopOnce.");
    return;
  }

  if (wait_result == WSA_WAIT_FAILED) {
    LOGW("WSAWaitForMultipleEvents failed: {}", WSAGetLastError());
    return;
  }

  if (wait_result == WSA_WAIT_TIMEOUT) {
    // On a true timeout, deliver any pending artificial socket events and exit.
    if (has_artificial_events_pending_) {
      ProcessSocketEvents();
    }
    return;
  }

  // Dispatch the lowest-indexed signaled event.
  switch (wait_result - WSA_WAIT_EVENT_0) {
    case WSA_WAKEUP_EVENT:
      ProcessPendingTasks();
      break;
    case WSA_TIMER_EVENT:
      ProcessTimerTasksUpTo(CurrentTimestamp());
      break;
    default:  // WSA_SOCKET_EVENT
      ProcessSocketEvents();
      break;
  }
}

void EventLoopWin::SetCurrentThread() {
  if (attached_.load(std::memory_order_acquire)) {
    return;
  }
  // Store the setter as a member so the current-task-queue registration
  // persists for the lifetime of this event loop, not just this call.
  current_queue_setter_.emplace(this);
  attached_.store(true, std::memory_order_release);
}

void EventLoopWin::ClearCurrentThread() {
  // Must be called on the EventLoop's own thread (before the thread exits)
  // so that the thread_local TLS is correctly restored.  If this is not
  // called, ~EventLoopWin (which may run on a DIFFERENT thread) would
  // corrupt that other thread's TLS by resetting it to nullptr.
  DCHECK(IsCurrent());
  current_queue_setter_.reset();
}

// ---------------------------------------------------------------------------
// Task posting
// ---------------------------------------------------------------------------

void EventLoopWin::PostTaskImpl(absl::AnyInvocable<void() &&> task,
                                const Location& location) {
  MutexLock lock(&pending_lock_);
  pending_.push(std::move(task));
  WakeUp();
}

void EventLoopWin::PostDelayedTaskImpl(absl::AnyInvocable<void() &&> task,
                                       TimeDelta delay,
                                       absl::optional<Timestamp> start_time,
                                       const Location& location) {
  Timestamp now = CurrentTimestamp();
  if (start_time && now > *start_time) {
    delay -= (now - *start_time);
  }

  if (delay <= TimeDelta::Zero()) {
    PostTaskImpl(std::move(task), location);
    return;
  }

  {
    MutexLock lock(&pending_lock_);
    timer_tasks_.emplace(now + delay, next_sequence_num_++, std::move(task));
  }
  // Wake the event loop so ScheduleNextTimer() can re-arm for the new task.
  WakeUp();
}

// ---------------------------------------------------------------------------
// Private dispatch helpers
// ---------------------------------------------------------------------------

void EventLoopWin::ProcessPendingTasks() {
  ::WSAResetEvent(wakeup_ev_);

  // Swap out the pending queue under the lock so that tasks run without
  // holding it, allowing them to safely post further tasks.
  std::queue<absl::AnyInvocable<void() &&>> tasks;
  {
    MutexLock lock(&pending_lock_);
    tasks.swap(pending_);
  }

  while (!tasks.empty()) {
    std::move(tasks.front())();
    tasks.pop();
  }

  // A delayed task may have been posted during the above; re-arm the timer
  // so it fires at the correct time.
  ScheduleNextTimer();
}

void EventLoopWin::ProcessTimerTasksUpTo(Timestamp now) {
  // Cancel the current one-shot timer before running tasks.  Tasks may post
  // new delayed tasks, and StartOneShotTimer() requires timer_id_ == 0.
  high_resolution_timer_.Cancel();
  timer_ev_.Cancel();

  // Extract all due tasks under the lock, then run them outside the lock so
  // that tasks may safely post further tasks (or cancel this event loop).
  std::vector<DelayedTask> due;
  {
    MutexLock lock(&pending_lock_);
    while (!timer_tasks_.empty() && timer_tasks_.top().due_time() <= now) {
      // priority_queue::top() returns const T&; we const_cast because
      // DelayedTask::task_ is declared mutable and the element is about
      // to be popped anyway.
      due.push_back(std::move(const_cast<DelayedTask&>(timer_tasks_.top())));
      timer_tasks_.pop();
    }
  }

  for (auto& info : due) {
    info.Run();
  }

  // Re-arm for the next pending delayed task, if any.
  ScheduleNextTimer();
}

void EventLoopWin::ProcessSocketEvents() {
  // Reset the shared socket event *before* enumerating sockets so that any
  // new network activity arriving while we process this batch will re-signal
  // socket_ev_ and be caught in the next iteration.
  ::WSAResetEvent(socket_ev_);
  has_artificial_events_pending_ = false;

  // Snapshot the fd list so that listener callbacks may safely call
  // RegisterSocket / UnregisterSocket without invalidating our iterator.
  std::vector<SocketFd> fds;
  fds.reserve(registered_sockets_.size());
  for (const auto& [fd, reg] : registered_sockets_) {
    fds.push_back(fd);
  }

  for (SocketFd fd : fds) {
    auto it = registered_sockets_.find(fd);
    if (it == registered_sockets_.end()) {
      // Socket was unregistered by a prior callback in this same batch.
      continue;
    }

    // Query and clear the network event record for this socket.
    // We pass nullptr as hEventObject because socket_ev_ was already reset
    // above; passing it again here would be redundant and would wipe any
    // new signals that arrived since the reset.
    WSANETWORKEVENTS net_events{};
    SocketEventMask mask = 0;
    if (::WSAEnumNetworkEvents(fd, /*hEventObject=*/nullptr, &net_events) !=
        SOCKET_ERROR) {
      if (net_events.lNetworkEvents & (FD_READ | FD_ACCEPT))
        mask |= kSocketEventReadable;
      if (net_events.lNetworkEvents & FD_WRITE)
        mask |= kSocketEventWritable;
      if (net_events.lNetworkEvents & (FD_CLOSE | FD_OOB))
        mask |= kSocketEventError;
    }

    // Merge any events injected via ArtificiallyNotifyEvent().
    mask |= it->second.artificial_events;
    it->second.artificial_events = 0;

    if (mask != 0) {
      it->second.listener->OnSocketEvent(this, fd, mask);
    }
  }
}

void EventLoopWin::ScheduleNextTimer() {
  TimeDelta remaining = TimeDelta::Zero();
  {
    MutexLock lock(&pending_lock_);
    if (timer_tasks_.empty()) {
      high_resolution_timer_.Cancel();
      timer_ev_.Cancel();
      return;
    }
    Timestamp next = timer_tasks_.top().due_time();
    remaining = next - CurrentTimestamp();
  }

  high_resolution_timer_.Cancel();
  timer_ev_.Cancel();

  if (remaining <= TimeDelta::Zero()) {
    remaining = TimeDelta::Micros(1);
  }

  if (high_resolution_timer_.IsValid()) {
    if (high_resolution_timer_.StartOneShot(remaining))
      return;
    LOGW("High-resolution waitable timer failed; permanently falling back: {}",
         ::GetLastError());
    high_resolution_timer_.Close();
  }

  UINT delay_ms =
      static_cast<UINT>(remaining.RoundUpTo(TimeDelta::Millis(1)).ms());
  delay_ms = std::max<UINT>(1, delay_ms);
  timer_ev_.StartOneShotTimer(delay_ms);
}

}  // namespace base
