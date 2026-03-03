/*
 *  Copyright 2019 The WebRTC Project Authors. All rights reserved.
 *
 *  Use of this source code is governed by a BSD-style license
 *  that can be found in the LICENSE file in the root of the source
 *  tree. An additional intellectual property rights grant can be found
 *  in the file PATENTS.  All contributing project authors may
 *  be found in the AUTHORS file in the root of the source tree.
 */

#ifndef BASE_TASK_QUEUE_STDLIB_H_
#define BASE_TASK_QUEUE_STDLIB_H_

#include <memory>

#include "task_queue/task_queue_factory.h"

namespace aegix::base {

std::unique_ptr<TaskQueueFactory> CreateTaskQueueStdlibFactory();

}  // namespace aegix::base

#endif  // BASE_TASK_QUEUE_STDLIB_H_
