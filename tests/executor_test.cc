/*
 *  Copyright 2019 The WebRTC Project Authors. All rights reserved.
 *
 *  Use of this source code is governed by a BSD-style license
 *  that can be found in the LICENSE file in the root of the source
 *  tree. An additional intellectual property rights grant can be found
 *  in the file PATENTS.  All contributing project authors may
 *  be found in the AUTHORS file in the root of the source tree.
 */
#include "io/executor.h"

#include <atomic>
#include <cstdint>
#include <memory>
#include <utility>
#include <vector>

#if defined(__OS_WIN__)
#include <windows.h>
#endif

#include <gtest/gtest.h>

#include "absl/cleanup/cleanup.h"
#include "event.h"
#include "time_utils.h"
#include "units/time_delta.h"

namespace base {
namespace {

// Avoids a dependency to system_wrappers.
void SleepFor(TimeDelta duration) {
  Event event;
  event.Wait(duration);
}

// Helper: creates a named Executor with normal priority.
std::unique_ptr<Executor> CreateExecutor(
    absl::string_view name,
    ThreadPriority priority = ThreadPriority::kNormal) {
  return std::make_unique<Executor>(name, priority);
}

// ---------------------------------------------------------------------------
// Basic construction and identity
// ---------------------------------------------------------------------------

TEST(ExecutorTest, Construct) {
  auto queue = CreateExecutor("Construct");
  EXPECT_FALSE(queue->IsCurrent());
}

TEST(ExecutorTest, PostAndCheckCurrent) {
  auto queue = CreateExecutor("PostAndCheckCurrent");
  Event event;

  EXPECT_FALSE(queue->IsCurrent());

  queue->PostTask([&event, &queue] {
    EXPECT_TRUE(queue->IsCurrent());
    event.Set();
  });
  EXPECT_TRUE(event.Wait(TimeDelta::Seconds(1)));
}

TEST(ExecutorTest, PostCustomTask) {
  auto queue = CreateExecutor("PostCustomTask");
  Event ran;

  class CustomTask {
   public:
    explicit CustomTask(Event* ran) : ran_(ran) {}
    void operator()() { ran_->Set(); }

   private:
    Event* const ran_;
  } my_task(&ran);

  queue->PostTask(my_task);
  EXPECT_TRUE(ran.Wait(TimeDelta::Seconds(1)));
}

// ---------------------------------------------------------------------------
// Delayed tasks
// ---------------------------------------------------------------------------

TEST(ExecutorTest, PostDelayedZero) {
  auto queue = CreateExecutor("PostDelayedZero");
  Event event;

  queue->PostDelayedTask([&event] { event.Set(); }, TimeDelta::Zero());
  EXPECT_TRUE(event.Wait(TimeDelta::Seconds(1)));
}

TEST(ExecutorTest, PostDelayedTaskWithMicrosecondDelay) {
  auto queue = std::make_unique<Executor>("PostDelayedTaskWithMicrosecondDelay",
                                          ThreadPriority::kHigh, true);
  Event event;
  const Timestamp deadline =
      CurrentTimestamp() + TimeDelta::Micros(500);
  Timestamp executed_at = deadline;

  queue->PostDelayedTask(
      [&] {
        executed_at = CurrentTimestamp();
        event.Set();
      },
      TimeDelta::Micros(500));

  EXPECT_TRUE(event.Wait(TimeDelta::Seconds(1)));
  EXPECT_GE(executed_at, deadline);
}

TEST(ExecutorTest, PostFromQueue) {
  auto queue = CreateExecutor("PostFromQueue");
  Event event;

  queue->PostTask(
      [&event, &queue] { queue->PostTask([&event] { event.Set(); }); });
  EXPECT_TRUE(event.Wait(TimeDelta::Seconds(1)));
}

TEST(ExecutorTest, PostDelayed) {
  auto queue = CreateExecutor("PostDelayed", ThreadPriority::kHigh);
  Event event;

  int64_t start = CurrentTimeMillis();
  queue->PostDelayedTask(
      [&event, &queue] {
        EXPECT_TRUE(queue->IsCurrent());
        event.Set();
      },
      TimeDelta::Millis(100));
  EXPECT_TRUE(event.Wait(TimeDelta::Seconds(1)));
  int64_t end = CurrentTimeMillis();
  EXPECT_GE(end - start, 90u);
  EXPECT_NEAR(end - start, 190u, 100u);  // Accept 90-290.
}

TEST(ExecutorTest, PostMultipleDelayed) {
  auto queue = CreateExecutor("PostMultipleDelayed");

  std::vector<Event> events(100);
  for (int i = 0; i < 100; ++i) {
    Event* event = &events[i];
    queue->PostDelayedTask(
        [event, &queue] {
          EXPECT_TRUE(queue->IsCurrent());
          event->Set();
        },
        TimeDelta::Millis(i));
  }

  for (Event& e : events)
    EXPECT_TRUE(e.Wait(TimeDelta::Seconds(1)));
}

// Verifies that a pending delayed task is cancelled (not run) when the
// executor is destroyed, and that the task object itself is eventually deleted.
TEST(ExecutorTest, PostDelayedAfterDestruct) {
  Event run;
  Event deleted;
  auto queue = CreateExecutor("PostDelayedAfterDestruct");
  absl::Cleanup cleanup = [&deleted] { deleted.Set(); };
  queue->PostDelayedTask([&run, cleanup = std::move(cleanup)] { run.Set(); },
                         TimeDelta::Millis(100));
  // Destroy the queue (auto-stops the executor).
  queue = nullptr;
  // Task should be deleted (the cleanup fires when DelayedTask is dropped).
  EXPECT_TRUE(deleted.Wait(TimeDelta::Seconds(1)));
  // Task should NOT have run (loop exited before the 100 ms timer fired).
  EXPECT_FALSE(run.Wait(TimeDelta::Zero()));
}

// ---------------------------------------------------------------------------
// Task reuse / move semantics
// ---------------------------------------------------------------------------

TEST(ExecutorTest, PostAndReuse) {
  Event event;
  auto post_queue = CreateExecutor("PostQueue");
  auto reply_queue = CreateExecutor("ReplyQueue");

  int call_count = 0;

  class ReusedTask {
   public:
    ReusedTask(int* counter, Executor* reply_queue, Event* event)
        : counter_(*counter), reply_queue_(reply_queue), event_(*event) {
      EXPECT_EQ(counter_, 0);
    }
    ReusedTask(ReusedTask&&) = default;
    ReusedTask& operator=(ReusedTask&&) = delete;

    void operator()() && {
      if (++counter_ == 1) {
        reply_queue_->PostTask(std::move(*this));
      } else {
        EXPECT_EQ(counter_, 2);
        EXPECT_TRUE(reply_queue_->IsCurrent());
        event_.Set();
      }
    }

   private:
    int& counter_;
    Executor* const reply_queue_;
    Event& event_;
  };

  ReusedTask task(&call_count, reply_queue.get(), &event);
  post_queue->PostTask(std::move(task));
  EXPECT_TRUE(event.Wait(TimeDelta::Seconds(1)));
}

// ---------------------------------------------------------------------------
// High-volume posting
// ---------------------------------------------------------------------------

TEST(ExecutorTest, PostALot) {
  class BlockingCounter {
   public:
    explicit BlockingCounter(int initial_count) : count_(initial_count) {}

    void DecrementCount() {
      if (count_.fetch_sub(1, std::memory_order_acq_rel) == 1) {
        event_.Set();
      }
    }
    bool Wait(TimeDelta give_up_after) { return event_.Wait(give_up_after); }

   private:
    std::atomic<int> count_;
    Event event_;
  };

  static constexpr int kTaskCount = 0xffff;
  Event posting_done;
  BlockingCounter all_destroyed(kTaskCount);

  int tasks_executed = 0;
  auto task_queue = CreateExecutor("PostALot");

  task_queue->PostTask([&] {
    for (int i = 0; i < kTaskCount; ++i) {
      absl::Cleanup cleanup = [&] { all_destroyed.DecrementCount(); };
      task_queue->PostTask([&tasks_executed, cleanup = std::move(cleanup)] {
        ++tasks_executed;
      });
    }
    posting_done.Set();
  });

  posting_done.Wait(Event::kForever);
  // Destroy the queue — pending tasks are dropped but their destructors run.
  task_queue = nullptr;

  EXPECT_TRUE(all_destroyed.Wait(TimeDelta::Minutes(1)));
  EXPECT_LE(tasks_executed, kTaskCount);
}

// ---------------------------------------------------------------------------
// Memory ordering / FIFO guarantee
// ---------------------------------------------------------------------------

TEST(ExecutorTest, PostTwoWithSharedUnprotectedState) {
  struct SharedState {
    int state = 0;
  } state;

  auto queue = CreateExecutor("PostTwoWithSharedUnprotectedState");
  Event done;
  queue->PostTask([&state, &queue, &done] {
    queue->PostTask([&state] { state.state = 1; });
    queue->PostTask([&state, &done] {
      EXPECT_EQ(state.state, 1);
      done.Set();
    });
    EXPECT_EQ(state.state, 0);
  });
  EXPECT_TRUE(done.Wait(TimeDelta::Seconds(1)));
}

// ---------------------------------------------------------------------------
// Periodic / repeating delayed task
// ---------------------------------------------------------------------------

TEST(ExecutorTest, PostDelayedRepeating16ms) {
  auto queue = CreateExecutor("PostDelayedRepeating", ThreadPriority::kHigh);
  Event done;

  static constexpr int kRepeatCount = 100;
  static constexpr TimeDelta kInterval = TimeDelta::Millis(16);

  struct PeriodicTask {
    Executor* queue;
    Event* done;
    int count = 0;
    int64_t last_ms = 0;

    void operator()() && {
      const int64_t now_ms = CurrentTimeMillis();
      if (count > 0) {
        printf("[%3d] interval = %lld ms\n", count,
               static_cast<long long>(now_ms - last_ms));
      }
      last_ms = now_ms;
      if (++count < kRepeatCount) {
        queue->PostDelayedTask(std::move(*this), kInterval);
      } else {
        done->Set();
      }
    }
  };

  queue->PostDelayedTask(PeriodicTask{queue.get(), &done}, kInterval);
  EXPECT_TRUE(done.Wait(TimeDelta::Seconds(10)));
}

// ---------------------------------------------------------------------------
// Multiple independent executors
// ---------------------------------------------------------------------------

TEST(ExecutorTest, CrossQueueSyncPost) {
  auto queue_a = CreateExecutor("CrossQueueA");
  auto queue_b = CreateExecutor("CrossQueueB");
  Event done;

  queue_a->PostTask([&queue_b, &done] {
    Event inner;
    queue_b->PostTask([&inner] { inner.Set(); });
    EXPECT_TRUE(inner.Wait(TimeDelta::Seconds(1)));
    done.Set();
  });
  EXPECT_TRUE(done.Wait(TimeDelta::Seconds(2)));
}

#if defined(__OS_WIN__)
void CALLBACK ApcProc(ULONG_PTR data) {
  reinterpret_cast<Event*>(data)->Set();
}

TEST(ExecutorTest, QueueUserAPC) {
  auto queue = CreateExecutor("ApcCompat");
  Event done;
  queue->PostTask([&done] {
    QueueUserAPC(&ApcProc, GetCurrentThread(),
                 reinterpret_cast<ULONG_PTR>(&done));
  });
  EXPECT_TRUE(done.Wait(TimeDelta::Seconds(1)));
}
#endif  // defined(__OS_WIN__)

}  // namespace
}  // namespace base
