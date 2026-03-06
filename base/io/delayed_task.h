/*
 *  Copyright 2016 The WebRTC Project Authors. All rights reserved.
 *
 *  Use of this source code is governed by a BSD-style license
 *  that can be found in the LICENSE file in the root of the source
 *  tree. An additional intellectual property rights grant can be found
 *  in the file PATENTS.  All contributing project authors may
 *  be found in the AUTHORS file in the root of the source tree.
 */

#ifndef BASE_IO_DELAYED_TASK_H_
#define BASE_IO_DELAYED_TASK_H_

#include <cstdint>
#include <utility>

#include "absl/functional/any_invocable.h"
#include "checks.h"
#include "units/timestamp.h"

namespace base {

class DelayedTask {
 public:
  // Default ctor needed to support priority_queue::pop().
  DelayedTask() {}
  // `due_time` is the absolute deadline, pre-computed by the caller.
  // `sequence_num` is a caller-managed monotonic counter used to preserve
  // FIFO order among tasks with the same due_time.
  DelayedTask(Timestamp due_time,
              uint64_t sequence_num,
              absl::AnyInvocable<void() &&> task)
      : due_time_(due_time),
        sequence_num_(sequence_num),
        task_(std::move(task)) {}
  DelayedTask(DelayedTask&&) = default;

  // Implement for priority_queue: earlier due_time has higher priority;
  // sequence_num breaks ties to preserve FIFO insertion order.
  bool operator>(const DelayedTask& other) const {
    if (due_time_ > other.due_time_)
      return true;

    if (due_time_ < other.due_time_)
      return false;

    return sequence_num_ > other.sequence_num_;
  }

  // Required by priority_queue::pop().
  DelayedTask& operator=(DelayedTask&& other) = default;

  // See below for why this method is const.
  void Run() const {
    DCHECK(task_);
    std::move(task_)();
  }

  Timestamp due_time() const { return due_time_; }

 private:
  Timestamp due_time_ = Timestamp::Zero();
  // Tie-breaker: preserves FIFO order for tasks with equal due_time.
  uint64_t sequence_num_ = 0;

  // `task` needs to be mutable because std::priority_queue::top() returns
  // a const reference and a key in an ordered queue must not be changed.
  // There are two basic workarounds, one using const_cast, which would also
  // make the key (`due_time`), non-const and the other is to make the non-key
  // (`task`), mutable.
  // Because of this, the `task` variable is made private and can only be
  // mutated by calling the `Run()` method.
  mutable absl::AnyInvocable<void() &&> task_;
};

}  // namespace base

#endif  // BASE_IO_DELAYED_TASK_INFO_H_
