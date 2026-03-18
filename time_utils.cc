/*
 *  Copyright 2004 The WebRTC Project Authors. All rights reserved.
 *
 *  Use of this source code is governed by a BSD-style license
 *  that can be found in the LICENSE file in the root of the source
 *  tree. An additional intellectual property rights grant can be found
 *  in the file PATENTS.  All contributing project authors may
 *  be found in the AUTHORS file in the root of the source tree.
 */
#include "time_utils.h"

#include <atomic>
#include <chrono>

namespace base {

std::atomic<int64_t> g_time_offset_nanos{0};

int64_t CurrentTimeNanos() {
  auto now = std::chrono::steady_clock::now();
  return std::chrono::duration_cast<std::chrono::nanoseconds>(
             now.time_since_epoch())
             .count() +
         g_time_offset_nanos.load(std::memory_order_acquire);
}

int64_t CurrentTimeMicros() {
  return CurrentTimeNanos() / kNumNanosecsPerMicrosec;
}

int64_t CurrentTimeMillis() {
  return CurrentTimeNanos() / kNumNanosecsPerMillisec;
}

Timestamp CurrentTimestamp() {
  return Timestamp::Micros(CurrentTimeMicros());
}

void SyncTime(int64_t time_offset_nanos) {
  g_time_offset_nanos.store(time_offset_nanos, std::memory_order_release);
}

void SetBaseNanos(int64_t base_nanos) {
  int64_t new_base =
      base_nanos - std::chrono::duration_cast<std::chrono::nanoseconds>(
                       std::chrono::steady_clock::now().time_since_epoch())
                       .count();
  g_time_offset_nanos.store(new_base, std::memory_order_release);
}

}  // namespace base