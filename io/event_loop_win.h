#ifndef BASE_IO_EVENT_LOOP_WIN_H_
#define BASE_IO_EVENT_LOOP_WIN_H_
#include <cstdint>
#include <queue>
#include <unordered_map>
#include <vector>
// clang-format off
// clang formating would change include order.
//   1. <winsock2.h> must precede <windows.h> to avoid winsock/winsock2 conflicts.
//   2. <mmsystem.h> requires <windows.h> to have been included first.
#include "multimedia_timer.h"
#include "high_resolution_timer_win.h"
// clang-format on
#include "checks.h"
#include "delayed_task.h"
#include "event_loop.h"
#include "mutex.h"
#include "units/timestamp.h"

namespace base {

class EventLoopWin : public EventLoop {
 public:
  explicit EventLoopWin(bool enable_high_resolution_timer = true);
  ~EventLoopWin() override;

  bool SupportsEdgeTriggered() const override { return false; }

  ABSL_MUST_USE_RESULT bool RegisterSocket(
      SocketFd fd,
      SocketEventMask events,
      SocketEventListener* listener) override;

  ABSL_MUST_USE_RESULT bool UnregisterSocket(SocketFd fd) override;

  ABSL_MUST_USE_RESULT bool RearmSocket(SocketFd fd,
                                        SocketEventMask events) override;

  ABSL_MUST_USE_RESULT bool ArtificiallyNotifyEvent(
      SocketFd fd,
      SocketEventMask events) override;

  // Runs a single iteration of the event loop.  The iteration will run for at
  // most |default_timeout|.
  void RunEventLoopOnce(TimeDelta default_timeout) override;

  void SetCurrentThread() override;
  void ClearCurrentThread() override;

  void WakeUp() override { ::WSASetEvent(wakeup_ev_); }

 protected:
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

  // Drains pending_ and runs all queued tasks (called on WSA_WAKEUP_EVENT).
  void ProcessPendingTasks();

  // Runs all timer_tasks_ whose due_time <= |now| (called on WSA_TIMER_EVENT).
  void ProcessTimerTasksUpTo(Timestamp now);

  // Dispatches network events to registered socket listeners
  // (called on WSA_SOCKET_EVENT, or on timeout when artificial events exist).
  void ProcessSocketEvents();

  // Arms timer_ev_ for the earliest pending delayed task; cancels the timer
  // if no tasks are queued.
  void ScheduleNextTimer();

 private:
  WSAEVENT wakeup_ev_;
  WSAEVENT socket_ev_;
  HighResolutionTimerWin high_resolution_timer_;
  MultimediaTimer timer_ev_;
  // Pass WSA_INFINITE (0xFFFFFFFF) to WSAWaitForMultipleEvents to wait forever.
  static constexpr DWORD kForeverMs = WSA_INFINITE;
  // Per-socket registration state.
  struct SocketRegistration {
    SocketEventMask events = 0;
    SocketEventListener* listener = nullptr;
    // Bitmask injected via ArtificiallyNotifyEvent(); delivered on the next
    // ProcessSocketEvents() call even if no real network event occurred.
    SocketEventMask artificial_events = 0;
  };
  std::unordered_map<SocketFd, SocketRegistration> registered_sockets_;

  using DelayedTaskList = std::priority_queue<DelayedTask,
                                              std::vector<DelayedTask>,
                                              std::greater<DelayedTask>>;

  // Since priority_queue<> by default orders items in terms of
  // largest->smallest, using std::less<>, and we want smallest->largest,
  // we would like to use std::greater<> here.
  DelayedTaskList timer_tasks_;

  Mutex pending_lock_;
  uint64_t next_sequence_num_ = 0;
  std::queue<absl::AnyInvocable<void() &&>> pending_;
  bool has_artificial_events_pending_ = false;
  std::atomic<bool> attached_;
  std::atomic<bool> stop_;
  // Holds the current-task-queue registration while the thread is running.
  // Set by SetCurrentThread(); cleared by ClearCurrentThread() before thread exit.
  absl::optional<CurrentTaskQueueSetter> current_queue_setter_;
};

}  // namespace base
#endif  // BASE_IO_EVENT_LOOP_WIN_H_
