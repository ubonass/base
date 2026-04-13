// Copyright 2022 The Chromium Authors. All rights reserved.
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "event_loop_libevent.h"

#include <memory>
#include <utility>

#if defined(__linux__)
#include <sys/timerfd.h>
#include <unistd.h>
#endif

#include "checks.h"
#include "event2/event.h"
#include "event2/event_struct.h"
#include "event2/thread.h"
#include "time_utils.h"

namespace base {

namespace {

using LibeventEventMask = short;  // NOLINT(runtime/int)

SocketEventMask LibeventEventMaskToEvents(int events) {
  return ((events & EV_READ) ? kSocketEventReadable : 0) |
         ((events & EV_WRITE) ? kSocketEventWritable : 0);
}

LibeventEventMask EventsToLibeventEventMask(SocketEventMask events) {
  return ((events & kSocketEventReadable) ? EV_READ : 0) |
         ((events & kSocketEventWritable) ? EV_WRITE : 0);
}

struct LibeventConfigDeleter {
  void operator()(event_config* config) { event_config_free(config); }
};

// Creates an event_base, selecting the most efficient I/O backend available.
//
// When |force_level_triggered| is false we explicitly require edge-triggered
// support (EV_FEATURE_ET), which causes libevent to choose:
//   - epoll  on Linux
//   - kqueue on macOS / iOS
// If the system has no ET-capable backend we fall back to the libevent default.
//
// When |force_level_triggered| is true, epoll and kqueue are explicitly
// avoided so a level-triggered backend (poll / select) is used instead.
event_base* CreateEventBase(bool force_level_triggered) {
  // Threading support is required for the thread-safe event_base_loopexit()
  // used by WakeUp(). Initialised once per process via a static local.
  static int threads_initialized = []() {
#ifdef _WIN32
    return evthread_use_windows_threads();
#else
    return evthread_use_pthreads();
#endif
  }();
  DCHECK_EQ(threads_initialized, 0);

  std::unique_ptr<event_config, LibeventConfigDeleter> config(
      event_config_new());

  if (force_level_triggered) {
    // epoll and kqueue are the only libevent backends that support
    // edge-triggered I/O. Avoid them to guarantee level-triggered semantics.
    event_config_avoid_method(config.get(), "epoll");
    event_config_avoid_method(config.get(), "kqueue");
    return event_base_new_with_config(config.get());
  }

  // Prefer the most efficient OS-native edge-triggered backend:
  //   Linux       -> epoll
  //   macOS / iOS -> kqueue
  event_config_require_features(config.get(), EV_FEATURE_ET);
  event_base* base = event_base_new_with_config(config.get());
  if (base != nullptr) {
    return base;
  }

  // The system does not support edge-triggered I/O; fall back gracefully.
  std::unique_ptr<event_config, LibeventConfigDeleter> fallback_config(
      event_config_new());
  return event_base_new_with_config(fallback_config.get());
}

}  // namespace

// ---------------------------------------------------------------------------
// Construction / destruction
// ---------------------------------------------------------------------------

LibeventEventLoop::LibeventEventLoop(bool force_level_triggered)
    : base_(CreateEventBase(force_level_triggered)),
      edge_triggered_(event_base_get_features(base_) & EV_FEATURE_ET),
      stop_(false),
      artifical_event_timer_(evtimer_new(
          base_,
          [](evutil_socket_t, LibeventEventMask, void* arg) {
            static_cast<LibeventEventLoop*>(arg)->ActivateArtificialEvents();
          },
          this)) {
  CHECK_LE(sizeof(event), event_get_struct_event_size())
      << "libevent ABI mismatch: sizeof(event) is larger than the size "
         "libevent was compiled with";

#if defined(__linux__)
  // Create a single timerfd that drives all delayed tasks. Using one timerfd
  // for the entire event loop is far more efficient than a per-task kernel
  // object and avoids the overhead of repeatedly adding/removing evtimers.
  timer_fd_ = timerfd_create(CLOCK_MONOTONIC, TFD_NONBLOCK | TFD_CLOEXEC);
  CHECK(timer_fd_ >= 0) << "timerfd_create failed";

  // Wrap the timerfd in a persistent libevent read event so that libevent
  // monitors it as part of the normal epoll/kqueue wait.
  timer_fd_event_.reset(event_new(
      base_, timer_fd_, EV_READ | EV_PERSIST,
      [](evutil_socket_t fd, short /*events*/, void* arg) {
        // Consume the expiration counter; required before the fd is readable
        // again, and the count tells us how many expirations were missed.
        uint64_t expirations = 0;
        ssize_t n = read(fd, &expirations, sizeof(expirations));
        (void)n;
        static_cast<LibeventEventLoop*>(arg)->OnDelayedTaskTimer();
      },
      this));
  event_add(timer_fd_event_.get(), nullptr);
#else
  // On macOS / iOS / Windows use libevent's built-in one-shot evtimer.
  // We re-arm it manually after each expiration for the next deadline.
  delayed_task_timer_.reset(evtimer_new(
      base_,
      [](evutil_socket_t, short, void* arg) {
        static_cast<LibeventEventLoop*>(arg)->OnDelayedTaskTimer();
      },
      this));
#endif
}

LibeventEventLoop::~LibeventEventLoop() {
  event_del(artifical_event_timer_.get());
#if defined(__linux__)
  if (timer_fd_event_) {
    event_del(timer_fd_event_.get());
  }
  if (timer_fd_ >= 0) {
    close(timer_fd_);
    timer_fd_ = -1;
  }
#else
  if (delayed_task_timer_) {
    event_del(delayed_task_timer_.get());
  }
#endif
}

// ---------------------------------------------------------------------------
// Lifecycle
// ---------------------------------------------------------------------------

void LibeventEventLoop::SetCurrentThread() {
  current_task_queue_setter_.emplace(this);
}

void LibeventEventLoop::ClearCurrentThread() {
  DCHECK(IsCurrent());
  current_task_queue_setter_.reset();
}

// ---------------------------------------------------------------------------
// Socket events
// ---------------------------------------------------------------------------

bool LibeventEventLoop::RegisterSocket(SocketFd fd,
                                       SocketEventMask events,
                                       SocketEventListener* listener) {
  auto [it, success] =
      registration_map_.try_emplace(fd, this, fd, events, listener);
  return success;
}

bool LibeventEventLoop::UnregisterSocket(SocketFd fd) {
  fds_with_artifical_events_.erase(fd);
  return registration_map_.erase(fd);
}

bool LibeventEventLoop::RearmSocket(SocketFd fd, SocketEventMask events) {
  if (edge_triggered_) {
    FATAL() << "RearmSocket() called on an edge-triggered event loop";
    return false;
  }
  auto it = registration_map_.find(fd);
  if (it == registration_map_.end()) {
    return false;
  }
  it->second.Rearm(events);
  return true;
}

bool LibeventEventLoop::ArtificiallyNotifyEvent(SocketFd fd,
                                                SocketEventMask events) {
  auto it = registration_map_.find(fd);
  if (it == registration_map_.end()) {
    return false;
  }
  it->second.RecordArtificalEvents(events);
  fds_with_artifical_events_.insert(fd);
  if (!evtimer_pending(artifical_event_timer_.get(), nullptr)) {
    struct timeval tv = {0, 0};  // Fire immediately in the next iteration.
    evtimer_add(artifical_event_timer_.get(), &tv);
  }
  return true;
}

void LibeventEventLoop::ActivateArtificialEvents() {
  absl::flat_hash_set<SocketFd> fds_with_artifical_events;
  {
    using std::swap;
    swap(fds_with_artifical_events_, fds_with_artifical_events);
  }
  for (SocketFd fd : fds_with_artifical_events) {
    auto it = registration_map_.find(fd);
    if (it == registration_map_.end()) {
      continue;
    }
    it->second.MaybeNotifyArtificalEvents();
  }
}

// ---------------------------------------------------------------------------
// Event loop main entry
// ---------------------------------------------------------------------------

void LibeventEventLoop::RunEventLoopOnce(TimeDelta default_timeout) {
  if (!default_timeout.IsPlusInfinity()) {
    int64_t timeout_us = default_timeout.us();
    struct timeval tv;
    tv.tv_sec = static_cast<long>(timeout_us / 1'000'000);
    tv.tv_usec = static_cast<long>(timeout_us % 1'000'000);
    event_base_loopexit(base_, &tv);
  }
  event_base_loop(base_, EVLOOP_ONCE);

  // Drain immediate tasks that were posted during I/O callbacks or
  // delayed-task callbacks. Re-runs until empty so tasks-posted-by-tasks
  // are also executed within this iteration.
  DrainPendingTasks();
}

void LibeventEventLoop::WakeUp() {
  struct timeval tv = {0, 0};
  event_base_loopexit(base_, &tv);
}

// ---------------------------------------------------------------------------
// Task posting
// ---------------------------------------------------------------------------

void LibeventEventLoop::PostTaskImpl(absl::AnyInvocable<void() &&> task,
                                     const Location& /*location*/) {
  {
    MutexLock lock(&pending_lock_);
    pending_tasks_.push(std::move(task));
  }
  // Only interrupt the event loop when posting from another thread.
  // Posting from the event loop thread itself is picked up by
  // DrainPendingTasks() at the end of the current RunEventLoopOnce().
  if (!IsCurrent()) {
    WakeUp();
  }
}

void LibeventEventLoop::PostDelayedTaskImpl(absl::AnyInvocable<void() &&> task,
                                            TimeDelta delay,
                                            std::optional<Timestamp> start_time,
                                            const Location& location) {
  Timestamp now = CurrentTimestamp();
  if (start_time && now > *start_time) {
    delay -= (now - *start_time);
  }

  if (delay <= TimeDelta::Zero()) {
    PostTaskImpl(std::move(task), location);
    return;
  }

  // Capture fire_time as an absolute deadline now so the delay is measured
  // from the call site even if the lambda executes later on the event loop
  // thread.
  Timestamp fire_time = now + delay;
  // Route through PostTaskImpl so that ScheduleDelayedTask() — and all
  // libevent / timerfd calls it makes — always run on the event loop thread,
  // keeping the delayed_task_queue_ free of external locking.
  PostTaskImpl(
      [this, fire_time, task = std::move(task)]() mutable {
        ScheduleDelayedTask(fire_time, std::move(task));
      },
      location);
}

// ---------------------------------------------------------------------------
// Immediate task draining
// ---------------------------------------------------------------------------

void LibeventEventLoop::DrainPendingTasks() {
  while (true) {
    std::queue<absl::AnyInvocable<void() &&>> tasks;
    {
      MutexLock lock(&pending_lock_);
      if (pending_tasks_.empty()) {
        break;
      }
      std::swap(tasks, pending_tasks_);
    }
    while (!tasks.empty()) {
      std::move(tasks.front())();
      tasks.pop();
    }
  }
}

// ---------------------------------------------------------------------------
// Delayed task management  (event loop thread only)
// ---------------------------------------------------------------------------

void LibeventEventLoop::ScheduleDelayedTask(
    Timestamp fire_time,
    absl::AnyInvocable<void() &&> task) {
  // Re-arm only when the new task fires earlier than the current head.
  bool need_rearm = delayed_task_queue_.empty() ||
                    fire_time < delayed_task_queue_.top().due_time();
  delayed_task_queue_.push(DelayedTask(
      fire_time, next_delayed_task_sequence_num_++, std::move(task)));
  if (need_rearm) {
    ArmNextDelayedTask();
  }
}

void LibeventEventLoop::ArmNextDelayedTask() {
  if (delayed_task_queue_.empty()) {
    return;
  }

  int64_t delay_us =
      (delayed_task_queue_.top().due_time() - CurrentTimestamp()).us();
  if (delay_us < 0) {
    delay_us = 0;
  }

#if defined(__linux__)
  // timerfd_settime requires a non-zero it_value to arm the timer; use 1 ns
  // to signal "fire as soon as possible" when the deadline has already passed.
  struct itimerspec its = {};
  if (delay_us == 0) {
    its.it_value.tv_nsec = 1;
  } else {
    its.it_value.tv_sec = delay_us / 1'000'000;
    its.it_value.tv_nsec = (delay_us % 1'000'000) * 1'000;
  }
  timerfd_settime(timer_fd_, 0, &its, nullptr);
#else
  struct timeval tv;
  tv.tv_sec = static_cast<long>(delay_us / 1'000'000);
  tv.tv_usec = static_cast<long>(delay_us % 1'000'000);
  // evtimer is one-shot: delete any pending timer before adding a new one.
  evtimer_del(delayed_task_timer_.get());
  evtimer_add(delayed_task_timer_.get(), &tv);
#endif
}

void LibeventEventLoop::OnDelayedTaskTimer() {
  Timestamp now = CurrentTimestamp();
  while (!delayed_task_queue_.empty() &&
         delayed_task_queue_.top().due_time() <= now) {
    delayed_task_queue_.top().Run();
    delayed_task_queue_.pop();
  }
  // Re-arm for any tasks whose deadlines are still in the future.
  ArmNextDelayedTask();
}

// ---------------------------------------------------------------------------
// Registration (per-socket event wrapper)
// ---------------------------------------------------------------------------

LibeventEventLoop::Registration::Registration(LibeventEventLoop* loop,
                                              SocketFd fd,
                                              SocketEventMask events,
                                              SocketEventListener* listener)
    : loop_(loop), listener_(listener) {
  event_callback_fn callback = [](evutil_socket_t fd, LibeventEventMask events,
                                  void* arg) {
    auto* self = reinterpret_cast<LibeventEventLoop::Registration*>(arg);
    self->listener_->OnSocketEvent(self->loop_, fd,
                                   LibeventEventMaskToEvents(events));
  };

  if (loop_->SupportsEdgeTriggered()) {
    LibeventEventMask mask =
        EventsToLibeventEventMask(events) | EV_PERSIST | EV_ET;
    event_assign(&both_events_, loop_->base(), fd, mask, callback, this);
    event_add(&both_events_, nullptr);
  } else {
    event_assign(&read_event_, loop_->base(), fd, EV_READ, callback, this);
    event_assign(&write_event_, loop_->base(), fd, EV_WRITE, callback, this);
    Rearm(events);
  }
}

LibeventEventLoop::Registration::~Registration() {
  if (loop_->SupportsEdgeTriggered()) {
    event_del(&both_events_);
  } else {
    event_del(&read_event_);
    event_del(&write_event_);
  }
}

void LibeventEventLoop::Registration::RecordArtificalEvents(
    SocketEventMask events) {
  artificial_events_ |= events;
}

void LibeventEventLoop::Registration::MaybeNotifyArtificalEvents() {
  if (artificial_events_ == 0) {
    return;
  }
  SocketEventMask events = artificial_events_;
  artificial_events_ = 0;

  if (loop_->SupportsEdgeTriggered()) {
    event_active(&both_events_, EventsToLibeventEventMask(events), 0);
    return;
  }

  if (events & kSocketEventReadable) {
    event_active(&read_event_, EV_READ, 0);
  }
  if (events & kSocketEventWritable) {
    event_active(&write_event_, EV_WRITE, 0);
  }
}

void LibeventEventLoop::Registration::Rearm(SocketEventMask events) {
  DCHECK(!loop_->SupportsEdgeTriggered());
  if (events & kSocketEventReadable) {
    event_add(&read_event_, nullptr);
  }
  if (events & kSocketEventWritable) {
    event_add(&write_event_, nullptr);
  }
}

}  // namespace base
