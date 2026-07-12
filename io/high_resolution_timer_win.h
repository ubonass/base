#ifndef BASE_IO_HIGH_RESOLUTION_TIMER_WIN_H_
#define BASE_IO_HIGH_RESOLUTION_TIMER_WIN_H_

#include <windows.h>

#include <cstdint>
#include <limits>

#include "units/time_delta.h"

namespace base {

// A one-shot Windows waitable timer created with the high-resolution flag when
// the running OS supports it. Creation and arming failures are reported to the
// caller so it can permanently fall back to the legacy timer backend.
class HighResolutionTimerWin {
 public:
  explicit HighResolutionTimerWin(bool enabled = true) {
    if (enabled)
      TryCreate();
  }

  ~HighResolutionTimerWin() { Close(); }

  HighResolutionTimerWin(const HighResolutionTimerWin&) = delete;
  HighResolutionTimerWin& operator=(const HighResolutionTimerWin&) = delete;

  bool IsValid() const { return timer_ != nullptr; }
  HANDLE handle() const { return timer_; }

  bool StartOneShot(TimeDelta delay) {
    if (!timer_ || delay <= TimeDelta::Zero())
      return false;

    LARGE_INTEGER due_time;
    due_time.QuadPart = -MicrosToHundredNanoseconds(delay.us());
    return ::SetWaitableTimer(timer_, &due_time, 0, nullptr, nullptr, FALSE) !=
           FALSE;
  }

  void Cancel() {
    if (timer_)
      ::CancelWaitableTimer(timer_);
  }

  void Close() {
    if (timer_) {
      Cancel();
      ::CloseHandle(timer_);
      timer_ = nullptr;
    }
  }

  static int64_t MicrosToHundredNanoseconds(int64_t microseconds) {
    if (microseconds <= 0)
      return 1;
    constexpr int64_t kUnitsPerMicrosecond = 10;
    constexpr int64_t kMaxMicroseconds =
        std::numeric_limits<int64_t>::max() / kUnitsPerMicrosecond;
    if (microseconds > kMaxMicroseconds)
      return std::numeric_limits<int64_t>::max();
    return microseconds * kUnitsPerMicrosecond;
  }

 private:
  void TryCreate() {
    using CreateWaitableTimerExWFunction =
        HANDLE(WINAPI*)(LPSECURITY_ATTRIBUTES, LPCWSTR, DWORD, DWORD);
    HMODULE kernel32 = ::GetModuleHandleW(L"kernel32.dll");
    if (!kernel32)
      return;
    auto create_timer = reinterpret_cast<CreateWaitableTimerExWFunction>(
        ::GetProcAddress(kernel32, "CreateWaitableTimerExW"));
    if (!create_timer)
      return;

    // CREATE_WAITABLE_TIMER_HIGH_RESOLUTION was introduced after the original
    // waitable timer API. Keep the value local so older SDKs can build this
    // code; unsupported systems simply fail creation and use the legacy path.
    constexpr DWORD kCreateWaitableTimerHighResolution = 0x00000002;
    timer_ = create_timer(nullptr, nullptr, kCreateWaitableTimerHighResolution,
                          TIMER_MODIFY_STATE | SYNCHRONIZE);
  }

  HANDLE timer_ = nullptr;
};

}  // namespace base

#endif  // BASE_IO_HIGH_RESOLUTION_TIMER_WIN_H_
