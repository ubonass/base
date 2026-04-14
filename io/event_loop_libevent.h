#ifndef BASE_IO_EVENT_LOOP_LIBEVENT_H
#define BASE_IO_EVENT_LOOP_LIBEVENT_H

#include <memory>
#include "absl/types/optional.h"
#include <queue>
#include <utility>
#include <vector>

#include "absl/container/flat_hash_set.h"
#include "absl/container/node_hash_map.h"
#include "absl/functional/any_invocable.h"
#include "delayed_task.h"
#include "event2/event.h"
#include "event2/event_struct.h"
#include "event_loop.h"
#include "mutex.h"
#include "units/time_delta.h"
#include "units/timestamp.h"

namespace base {

// Deleter for libevent event objects allocated with event_new() /
// evtimer_new().
struct LibeventEventDeleter {
  void operator()(event* ev) const { event_free(ev); }
};

class LibeventEventLoop : public EventLoop {
 public:
  explicit LibeventEventLoop(bool force_level_triggered);

  ~LibeventEventLoop() override;

  // EventLoop implementation.
  bool SupportsEdgeTriggered() const override { return edge_triggered_; }

  bool RegisterSocket(SocketFd fd,
                      SocketEventMask events,
                      SocketEventListener* listener) override;

  bool UnregisterSocket(SocketFd fd) override;

  bool RearmSocket(SocketFd fd, SocketEventMask events) override;

  bool ArtificiallyNotifyEvent(SocketFd fd, SocketEventMask events) override;

  // Binds this event loop to the current thread so that IsCurrent() returns
  // true on that thread. Must be called once before RunEventLoopOnce().
  void SetCurrentThread() override;
  void ClearCurrentThread() override;

  void RunEventLoopOnce(TimeDelta default_timeout) override;

  // Can be called from another thread to wake up the event loop from a
  // blocking RunEventLoopOnce() call.
  void WakeUp() override;

  // TaskQueueBase implementation.
  bool IsQuitting() override { return stop_.load(std::memory_order_acquire); }

  void Stop() override {
    stop_.store(true, std::memory_order_release);
    WakeUp();
  }

  void PostTaskImpl(absl::AnyInvocable<void() &&> task,
                    const Location& location) override;

  void PostDelayedTaskImpl(absl::AnyInvocable<void() &&> task,
                           TimeDelta delay,
                           absl::optional<Timestamp> start_time,
                           const Location& location) override;

  event_base* base() { return base_; }

 private:
  void ActivateArtificialEvents();

  // Drains all pending immediate tasks. Loops until the queue is empty to
  // handle tasks that are themselves posted by tasks.
  void DrainPendingTasks();

  // Adds a delayed task to the priority queue and re-arms the OS timer if the
  // new task fires sooner than the current head. Must run on event loop thread.
  void ScheduleDelayedTask(Timestamp fire_time,
                           absl::AnyInvocable<void() &&> task);

  // Arms (or re-arms) the OS timer for the earliest pending delayed task.
  // Must run on the event loop thread.
  void ArmNextDelayedTask();

  // Called when the delayed-task timer fires. Executes all expired tasks and
  // re-arms the timer for the next deadline.
  void OnDelayedTaskTimer();

  class Registration {
   public:
    Registration(LibeventEventLoop* loop,
                 SocketFd fd,
                 SocketEventMask events,
                 SocketEventListener* listener);
    ~Registration();

    void Rearm(SocketEventMask events);

    // Record artificial events that should be notified on the next iteration of
    // the event loop.
    void RecordArtificalEvents(SocketEventMask events);

    // If any artificial events have been recorded, notify the listener about
    // them in the current iteration.
    void MaybeNotifyArtificalEvents();

   private:
    LibeventEventLoop* loop_;
    SocketEventListener* listener_;

    // Used for edge-triggered backends.
    event both_events_;
    // Used for level-triggered backends, since we may have to re-arm read
    // events and write events separately.
    event read_event_;
    event write_event_;

    // Recorded artificial events to be notified on the next iteration.
    SocketEventMask artificial_events_ = 0;
  };
  using RegistrationMap = absl::node_hash_map<SocketFd, Registration>;
  using DelayedTaskQueue = std::priority_queue<DelayedTask,
                                               std::vector<DelayedTask>,
                                               std::greater<DelayedTask>>;

  // ---- Core libevent state ------------------------------------------------
  event_base* base_;
  const bool edge_triggered_;

  // ---- Lifecycle ----------------------------------------------------------
  std::atomic<bool> stop_;

  // ---- Thread binding -----------------------------------------------------
  absl::optional<CurrentTaskQueueSetter> current_task_queue_setter_;

  // ---- Socket event registrations -----------------------------------------
  RegistrationMap registration_map_;
  std::unique_ptr<event, LibeventEventDeleter> artifical_event_timer_;
  absl::flat_hash_set<SocketFd> fds_with_artifical_events_;

  // ---- Immediate task queue (thread-safe via mutex) -----------------------
  Mutex pending_lock_;
  std::queue<absl::AnyInvocable<void() &&>> pending_tasks_;

  // ---- Delayed task queue (event loop thread only) ------------------------
  DelayedTaskQueue delayed_task_queue_;
  uint64_t next_delayed_task_sequence_num_ = 0;

#if defined(__linux__)
  // On Linux, a single timerfd manages all delayed tasks efficiently without
  // per-timer kernel objects.
  int timer_fd_ = -1;
  std::unique_ptr<event, LibeventEventDeleter> timer_fd_event_;
#else
  // On macOS / iOS / Windows, use libevent's built-in evtimer.
  std::unique_ptr<event, LibeventEventDeleter> delayed_task_timer_;
#endif
};

}  // namespace base

#endif  // BASE_IO_EVENT_LOOP_LIBEVENT_H
