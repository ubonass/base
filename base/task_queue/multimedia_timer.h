#ifndef BASE_TASK_QUEUE_MULTIMEDIA_TIMER_H_
#define BASE_TASK_QUEUE_MULTIMEDIA_TIMER_H_

// clang-format off
#include <winsock2.h>
#include <windows.h>
#include <mmsystem.h>
// clang-format on

#include "checks.h"

namespace base {

// One-shot multimedia timer backed by a manual-reset Win32 event.
//
// Usage:
//   MultimediaTimer t;
//   t.StartOneShotTimer(50);          // fire after 50 ms
//   WaitForSingleObject(*t.event_for_wait(), INFINITE);
//   t.Cancel();                        // also resets the event
//
// Note: WSAEVENT is typedef'd to HANDLE on Windows, so the same object can be
// waited on with both WaitForSingleObject and WSAWaitForMultipleEvents.
class MultimediaTimer {
 public:
  // Creates a manual-reset event in the nonsignaled state.
  MultimediaTimer() : event_(::CreateEvent(nullptr, TRUE, FALSE, nullptr)) {}

  ~MultimediaTimer() {
    Cancel();
    ::CloseHandle(event_);
  }

  MultimediaTimer(const MultimediaTimer&) = delete;
  MultimediaTimer& operator=(const MultimediaTimer&) = delete;

  // Arms a one-shot timer that signals event() after |delay_ms| milliseconds.
  // Must only be called when no timer is currently running (timer_id_ == 0).
  bool StartOneShotTimer(UINT delay_ms) {
    DCHECK_EQ(0u, timer_id_);
    DCHECK(event_ != nullptr);
    timer_id_ =
        ::timeSetEvent(delay_ms, 0, reinterpret_cast<LPTIMECALLBACK>(event_),
                       0, TIME_ONESHOT | TIME_CALLBACK_EVENT_SET);
    return timer_id_ != 0;
  }

  // Kills the pending timer (if any) and resets the event to nonsignaled.
  // Order matters: kill first, then reset, to avoid the race where the timer
  // fires between the reset and the kill, leaving the event spuriously set.
  void Cancel() {
    if (timer_id_) {
      ::timeKillEvent(timer_id_);
      timer_id_ = 0;
    }
    ::ResetEvent(event_);
  }

  // Returns a pointer to the underlying HANDLE so it can be passed directly
  // to WaitForSingleObject / WaitForMultipleObjects / WSAWaitForMultipleEvents.
  // (WSAEVENT == HANDLE on Windows, so no cast is required.)
  HANDLE* event_for_wait() { return &event_; }

 private:
  HANDLE event_ = nullptr;
  MMRESULT timer_id_ = 0;
};

}  // namespace base

#endif  // BASE_TASK_QUEUE_MULTIMEDIA_TIMER_H_
