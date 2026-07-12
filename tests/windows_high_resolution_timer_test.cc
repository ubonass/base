#include <gtest/gtest.h>

#if defined(_WIN32)
#include <windows.h>

#include <limits>

#include "io/high_resolution_timer_win.h"
#include "units/time_delta.h"

namespace base {
namespace {

TEST(WindowsHighResolutionTimerTest,
     ConvertsMicrosecondsToHundredNanoseconds) {
  EXPECT_EQ(HighResolutionTimerWin::MicrosToHundredNanoseconds(1), 10);
  EXPECT_EQ(HighResolutionTimerWin::MicrosToHundredNanoseconds(500), 5000);
}

TEST(WindowsHighResolutionTimerTest, ClampsNonPositiveDelayToMinimumTick) {
  EXPECT_EQ(HighResolutionTimerWin::MicrosToHundredNanoseconds(0), 1);
  EXPECT_EQ(HighResolutionTimerWin::MicrosToHundredNanoseconds(-1), 1);
}

TEST(WindowsHighResolutionTimerTest, SaturatesDelayConversionOnOverflow) {
  EXPECT_EQ(HighResolutionTimerWin::MicrosToHundredNanoseconds(
                std::numeric_limits<int64_t>::max()),
            std::numeric_limits<int64_t>::max());
}

TEST(WindowsHighResolutionTimerTest, SignalsWhenSupported) {
  HighResolutionTimerWin timer;
  if (!timer.IsValid())
    GTEST_SKIP() << "High-resolution waitable timers are not supported";

  ASSERT_TRUE(timer.StartOneShot(TimeDelta::Millis(1)));
  EXPECT_EQ(::WaitForSingleObject(timer.handle(), 1000), WAIT_OBJECT_0);
}

}  // namespace
}  // namespace base
#endif  // defined(_WIN32)
