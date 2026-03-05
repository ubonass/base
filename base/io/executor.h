/*
 *  Copyright 2019 The WebRTC Project Authors. All rights reserved.
 *
 *  Use of this source code is governed by a BSD-style license
 *  that can be found in the LICENSE file in the root of the source
 *  tree. An additional intellectual property rights grant can be found
 *  in the file PATENTS.  All contributing project authors may
 *  be found in the AUTHORS file in the root of the source tree.
 */

#ifndef BASE_IO_EXECUTOR_H_
#define BASE_IO_EXECUTOR_H_

#include <memory>

#include "event.h"
#include "event_loop.h"
#include "platform_thread.h"

namespace base {

// Executor owns a background thread running an EventLoop and exposes the
// TaskQueueBase interface so it can be used anywhere a task queue is expected.
class Executor {
 public:
  Executor(absl::string_view queue_name, ThreadPriority priority);

  ~Executor();

  void Stop();

  bool IsCurrent() const;

  void PostTask(absl::AnyInvocable<void() &&> task,
                const Location& location = Location());

  void PostDelayedTask(absl::AnyInvocable<void() &&> task,
                       TimeDelta delay,
                       std::optional<Timestamp> start_time = CurrentTimestamp(),
                       const Location& location = Location());

  EventLoop& event_loop() { return *event_loop_; }
  const EventLoop& event_loop() const { return *event_loop_; }

 protected:
  // Runs the main loop of the background thread.
  void RunThreadMain();

 private:
  std::unique_ptr<EventLoop> event_loop_;
  Event attached_event_;
  PlatformThread thread_;
};

}  // namespace base

#endif  // BASE_IO_EXECUTOR_H_
