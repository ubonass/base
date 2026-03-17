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

std::atomic<int64_t> s_time_offset_us{0};

int64_t CurrentTimeNanos() {
  auto now = std::chrono::steady_clock::now();
  return std::chrono::duration_cast<std::chrono::nanoseconds>(
             now.time_since_epoch())
             .count() +
         s_time_offset_us.load(std::memory_order_acquire) *
             kNumNanosecsPerMicrosec;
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

void SyncTime(int64_t time_from_server_offset_us) {
  s_time_offset_us.store(time_from_server_offset_us, std::memory_order_release);
}

}  // namespace base