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

// Executor
// ─────────────────────────────────────────────────────────────────────────────
// Combines a background PlatformThread with an EventLoop to form a self-
// contained, event-driven execution context.  It is the primary building block
// for components that need asynchronous I/O and/or a dedicated task queue.
//
// Lifecycle
//   1. Construction spawns the background thread and blocks the calling thread
//      until the EventLoop is fully initialised (via attached_event_).
//   2. Tasks may be posted from any thread via PostTask / PostDelayedTask.
//      They are executed serially on the background thread.
//   3. Call Stop() to drain the EventLoop and join the thread.  The destructor
//      calls Stop() automatically if it has not been called explicitly.
//
// Thread safety
//   PostTask and PostDelayedTask are thread-safe.  All other methods (Stop,
//   IsCurrent, event_loop accessors) must be called from outside the
//   background thread unless otherwise noted.
class Executor {
 public:
  // Creates the EventLoop, spawns a background thread named |queue_name| at
  // the given |priority|, and waits until the thread is ready to accept tasks.
  Executor(absl::string_view queue_name,
           ThreadPriority priority,
           bool enable_high_resolution_timer = true);

  // Calls Stop() if not already stopped, then destroys all resources.
  ~Executor();

  // Signals the EventLoop to stop and joins the background thread.
  // Must be called from a thread other than the background thread itself.
  void Stop();

  // Returns true when called from the background thread owned by this Executor.
  bool IsCurrent() const;

  // Posts |task| for immediate execution on the background thread.
  // Safe to call from any thread.  |location| is used for diagnostics.
  void PostTask(absl::AnyInvocable<void() &&> task,
                const Location& location = Location());

  // Posts |task| to run after |delay| has elapsed, measured from |start_time|
  // (defaults to now).  Safe to call from any thread.
  void PostDelayedTask(absl::AnyInvocable<void() &&> task,
                       TimeDelta delay,
                       absl::optional<Timestamp> start_time = CurrentTimestamp(),
                       const Location& location = Location());

  // Provides direct access to the underlying EventLoop for socket registration
  // and other I/O operations.  The non-const overload must only be used from
  // the background thread or before the thread is started.
  EventLoop& event_loop() { return *event_loop_; }
  const EventLoop& event_loop() const { return *event_loop_; }

 protected:
  // Entry point for the background thread.
  // Initialises thread-local state, signals attached_event_, then drives the
  // EventLoop until IsQuitting() becomes true.
  void RunThreadMain();

 private:
  // Platform-specific EventLoop implementation (e.g. EventLoopWin on Windows).
  std::unique_ptr<EventLoop> event_loop_;

  // One-shot event used to synchronise construction: the spawning thread waits
  // on this until the background thread has finished SetCurrentThread().
  Event attached_event_;

  // The background thread.  Joined (blocked) during Stop() / destruction.
  PlatformThread thread_;
};

}  // namespace base

#endif  // BASE_IO_EXECUTOR_H_
