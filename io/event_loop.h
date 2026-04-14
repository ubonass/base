// Copyright 2022 The Chromium Authors. All rights reserved.
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef BASE_IO_EVENT_LOOP_H_
#define BASE_IO_EVENT_LOOP_H_

#include <cstdint>
#include <memory>

#include "absl/base/attributes.h"
#include "cpp17_compat.h"
#include "socket.h"
#include "task_queue_base.h"
#include "units/time_delta.h"

namespace base {

// A bitmask indicating a set of I/O events.
using SocketEventMask = uint8_t;

BASE_INLINE_CONSTEXPR SocketEventMask kSocketEventReadable = 0x01;
BASE_INLINE_CONSTEXPR SocketEventMask kSocketEventWritable = 0x02;
BASE_INLINE_CONSTEXPR SocketEventMask kSocketEventError = 0x04;

class EventLoop;

// A listener associated with a file descriptor.
class SocketEventListener {
 public:
  virtual ~SocketEventListener() = default;

  virtual void OnSocketEvent(EventLoop* event_loop,
                             SocketFd fd,
                             SocketEventMask events) = 0;
};

// An abstraction for an event loop that can handle alarms and notify the
// listener about I/O events occuring to the registered UDP sockets.
//
// Note on error handling: while most of the methods below return a boolean to
// indicate whether the operation has succeeded or not, some will QUIC_BUG
// instead.
class EventLoop : public TaskQueueBase {
 public:
  virtual ~EventLoop() = default;

  // Indicates whether the event loop implementation supports edge-triggered
  // notifications.  If true, all of the events are permanent and are notified
  // as long as they are registered.  If false, whenever an event is triggered,
  // the event registration is unset and has to be re-armed using RearmSocket().
  virtual bool SupportsEdgeTriggered() const = 0;

  // Watches for all of the requested |events| that occur on the |fd| and
  // notifies the |listener| about them.  |fd| must not be already registered;
  // if it is, the function returns false.  The |listener| must be alive for as
  // long as it is registered.
  virtual ABSL_MUST_USE_RESULT bool RegisterSocket(
      SocketFd fd,
      SocketEventMask events,
      SocketEventListener* listener) = 0;
  // Removes the listener associated with |fd|.  Returns false if the listener
  // is not found.
  virtual ABSL_MUST_USE_RESULT bool UnregisterSocket(SocketFd fd) = 0;
  // Adds |events| to the list of the listened events for |fd|, given that |fd|
  // is already registered.  Must be only called if SupportsEdgeTriggered() is
  // false.
  virtual ABSL_MUST_USE_RESULT bool RearmSocket(SocketFd fd,
                                                SocketEventMask events) = 0;
  // Causes the |fd| to be notified of |events| on the next event loop iteration
  // even if none of the specified events has happened.
  virtual ABSL_MUST_USE_RESULT bool ArtificiallyNotifyEvent(
      SocketFd fd,
      SocketEventMask events) = 0;
  // Binds this event loop to the current thread so that IsCurrent() returns
  // true on that thread.  Must be called once at the start of the thread's
  // main loop.
  virtual void SetCurrentThread() = 0;

  // Clears the thread-local current-task-queue association established by
  // SetCurrentThread().  Must be called on the same thread before it exits,
  // to prevent the destructor (running on a different thread) from corrupting
  // another thread's TLS.
  virtual void ClearCurrentThread() = 0;

  // Wakes up a blocking RunEventLoopOnce() call, if any.
  virtual void WakeUp() = 0;

  // Runs a single iteration of the event loop.  The iteration will run for at
  // most |default_timeout|.
  virtual void RunEventLoopOnce(TimeDelta default_timeout) = 0;

  // Returns true after Stop() has been called.
  virtual bool IsQuitting() = 0;
};

}  // namespace base

#endif  // BASE_IO_EVENT_LOOP_H_
