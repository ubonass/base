#include <chrono>
#include <iostream>
#include <string>
#include <thread>

#include "async.h"
#include "task_queue/task_queue_factory.h"
#include "units/time_delta.h"

// ================================================================
// Helpers
// ================================================================

namespace {

// Elapsed milliseconds since a reference point (captured by value).
using Clock = std::chrono::steady_clock;
using TimePoint = Clock::time_point;

long long ElapsedMs(TimePoint t0) {
  return std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() -
                                                               t0)
      .count();
}

}  // namespace

// ================================================================
// Demo 1: async_call — immediate fire-and-forget
//
// Posts tasks to the queue and returns immediately.
// A trailing sync_call() acts as a barrier so the demo output is
// orderly, but the tasks themselves ran asynchronously.
// ================================================================
static void Demo1_AsyncCallImmediate(base::TaskQueueBase& queue) {
  std::cout << "\n=== Demo 1: async_call — immediate fire-and-forget ===\n";

  for (int i = 1; i <= 5; ++i) {
    base::async_call(queue, [i] {
      std::cout << "  [queue] task " << i << " running on queue thread\n";
    });
  }

  // Use sync_call as a barrier: blocks until all prior tasks complete.
  base::sync_call(queue, [] {});

  std::cout << "  [main]  all 5 tasks completed\n";
}

// ================================================================
// Demo 2: async_call — delayed fire-and-forget
//
// Schedules tasks with different delays via PostDelayedTask.
// The main thread waits long enough for every task to fire.
// ================================================================
static void Demo2_AsyncCallDelayed(base::TaskQueueBase& queue) {
  std::cout << "\n=== Demo 2: async_call — delayed fire-and-forget ===\n";

  const TimePoint t0 = Clock::now();

  base::async_call(
      queue,
      [t0] {
        std::cout << "  [queue] 100 ms task fired at +" << ElapsedMs(t0)
                  << " ms\n";
      },
      base::TimeDelta::Millis(100));

  base::async_call(
      queue,
      [t0] {
        std::cout << "  [queue] 200 ms task fired at +" << ElapsedMs(t0)
                  << " ms\n";
      },
      base::TimeDelta::Millis(200));

  base::async_call(
      queue,
      [t0] {
        std::cout << "  [queue] 300 ms task fired at +" << ElapsedMs(t0)
                  << " ms\n";
      },
      base::TimeDelta::Millis(300));

  // Wait for all delayed tasks to fire before moving on.
  std::this_thread::sleep_for(std::chrono::milliseconds(400));
  std::cout << "  [main]  all delayed tasks fired (elapsed: " << ElapsedMs(t0)
            << " ms)\n";
}

// ================================================================
// Demo 3: sync_call — synchronous call with return value
//
// Blocks the calling thread until the task on the queue completes,
// then delivers the return value back to the caller.
// Works for any return type (including void).
// ================================================================
static void Demo3_SyncCallReturnValue(base::TaskQueueBase& queue) {
  std::cout
      << "\n=== Demo 3: sync_call — synchronous call with return value ===\n";

  // int return type
  int answer = base::sync_call(queue, [] {
    std::cout << "  [queue] computing 6 * 7\n";
    return 6 * 7;
  });
  std::cout << "  [main]  received: " << answer << "\n";

  // std::string return type
  std::string name = base::sync_call(queue, [] {
    std::cout << "  [queue] building std::string\n";
    return std::string("aegix");
  });
  std::cout << "  [main]  received: \"" << name << "\"\n";

  // void return type
  base::sync_call(
      queue, [] { std::cout << "  [queue] void task (no return value)\n"; });
  std::cout << "  [main]  void task done\n";
}

// ================================================================
// Demo 4: sync_call — barrier / fence
//
// A common pattern: post several async tasks, then use sync_call
// to wait until they have all completed before proceeding.
// ================================================================
static void Demo4_SyncCallBarrier(base::TaskQueueBase& queue) {
  std::cout << "\n=== Demo 4: sync_call — barrier / fence ===\n";

  for (int i = 1; i <= 3; ++i) {
    base::async_call(
        queue, [i] { std::cout << "  [queue] background task " << i << "\n"; });
  }

  // This call blocks until all three async tasks above have run.
  base::sync_call(queue, [] {
    std::cout << "  [queue] barrier reached — all prior tasks done\n";
  });

  std::cout << "  [main]  barrier passed\n";
}

// ================================================================
// Demo 5: sync_call — same-thread deadlock protection
//
// TaskQueueBase provides IsCurrent(), so HasIsCurrent<TaskQueueBase>
// is true at compile time.  When sync_call detects at runtime that
// the caller is already on the executor's own thread, it invokes
// func() directly instead of posting — avoiding an inevitable
// deadlock (posting to self and blocking while already occupying
// the queue's execution slot).
// ================================================================
static void Demo5_DeadlockProtection(base::TaskQueueBase& queue) {
  std::cout
      << "\n=== Demo 5: sync_call — same-thread deadlock protection ===\n";

  base::sync_call(queue, [&queue] {
    std::cout << "  [queue] outer task: IsCurrent = "
              << (queue.IsCurrent() ? "true" : "false") << "\n";
    std::cout << "  [queue] calling sync_call again from within the queue...\n";

    // Without deadlock protection this would block forever.
    // base::sync_call detects IsCurrent() at runtime and executes directly.
    int inner = base::sync_call(queue, [] {
      std::cout << "  [queue] inner sync_call ran directly (no deadlock)\n";
      return 42;
    });

    std::cout << "  [queue] inner result = " << inner << "\n";
  });

  std::cout << "  [main]  demo 5 complete\n";
}

// ================================================================
// Demo 6: IsCurrent — queue identity check
//
// TaskQueueBase::IsCurrent() lets any code confirm whether it is
// running on a specific task queue.  Useful for DCHECKs and for
// conditional logic that must only run on a designated thread.
// ================================================================
static void Demo6_IsCurrent(base::TaskQueueBase& queue) {
  std::cout << "\n=== Demo 6: IsCurrent — queue identity check ===\n";

  std::cout << "  [main]  IsCurrent() from main thread: "
            << (queue.IsCurrent() ? "true" : "false") << "\n";

  base::sync_call(queue, [&queue] {
    std::cout << "  [queue] IsCurrent() from queue thread: "
              << (queue.IsCurrent() ? "true" : "false") << "\n";
  });
}

// ================================================================
// Demo 7: Multiple queues — cross-queue sync_call
//
// sync_call works across independent queues.  A task on queue A
// can synchronously invoke work on queue B (as long as B does not
// try to sync_call back into A, which would deadlock).
// ================================================================
static void Demo7_MultipleQueues(base::TaskQueueFactory& factory) {
  std::cout << "\n=== Demo 7: multiple queues — cross-queue sync_call ===\n";

  auto tq_a = factory.CreateTaskQueue(
      "queue-A", base::TaskQueueFactory::Priority::kNormal);
  auto tq_b = factory.CreateTaskQueue(
      "queue-B", base::TaskQueueFactory::Priority::kNormal);

  // From the main thread, sync_call into queue A, which sync_calls into queue
  // B.
  int result = base::sync_call(*tq_a, [&tq_b] {
    std::cout << "  [A] running on queue A, posting to queue B\n";
    int from_b = base::sync_call(*tq_b, [] {
      std::cout << "  [B] running on queue B, returning 99\n";
      return 99;
    });
    std::cout << "  [A] got " << from_b << " back from queue B\n";
    return from_b + 1;
  });

  std::cout << "  [main]  final result = " << result << "\n";
}

// ================================================================
// main
// ================================================================

int main() {
  auto factory = base::CreateDefaultTaskQueueFactory();
  auto tq = factory->CreateTaskQueue("demo-queue",
                                     base::TaskQueueFactory::Priority::kNormal);

  Demo1_AsyncCallImmediate(*tq);
  Demo2_AsyncCallDelayed(*tq);
  Demo3_SyncCallReturnValue(*tq);
  Demo4_SyncCallBarrier(*tq);
  Demo5_DeadlockProtection(*tq);
  Demo6_IsCurrent(*tq);
  Demo7_MultipleQueues(*factory);

  std::cout << "\nAll demos complete.\n";
  return 0;
}
