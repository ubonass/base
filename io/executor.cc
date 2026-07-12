#include "executor.h"

#include "checks.h"
#if defined(_WIN32)
#include "event_loop_win.h"
#else
#include "event_loop_libevent.h"
#endif

namespace base {

namespace {

// Factory function that returns the platform-appropriate EventLoop.
// Returns nullptr on unsupported platforms; the CHECK in the constructor
// turns this into an early, readable failure.
std::unique_ptr<EventLoop> CreateEventLoop(bool enable_high_resolution_timer) {
#if defined(_WIN32)
  return std::make_unique<EventLoopWin>(enable_high_resolution_timer);
#else
  (void)enable_high_resolution_timer;
  return std::make_unique<LibeventEventLoop>(false);
#endif
}

}  // namespace

// Constructor
// Initialises the EventLoop first, then spawns the background thread.
// SpawnJoinable() returns only after the thread has started (but not
// necessarily after it is ready), so we additionally wait on attached_event_
// to guarantee the EventLoop's thread-local state is set before the first
// PostTask() call from the caller's thread.
Executor::Executor(absl::string_view queue_name,
                   ThreadPriority priority,
                   bool enable_high_resolution_timer)
    : event_loop_(CreateEventLoop(enable_high_resolution_timer)),
      attached_event_(false, false) {
  CHECK(event_loop_) << "Failed to create EventLoop for Executor";
  thread_ =
      PlatformThread::SpawnJoinable([this] { RunThreadMain(); }, queue_name,
                                    ThreadAttributes().SetPriority(priority));
  // Block until RunThreadMain() has called SetCurrentThread() and signalled
  // that the EventLoop is ready to receive work.
  attached_event_.Wait(Event::kForever);
}

Executor::~Executor() {
  // Auto-stop if the caller never called Stop() explicitly, to avoid blocking
  // forever in ~PlatformThread() which joins the background thread.
  if (!event_loop_->IsQuitting()) {
    Stop();
  }
}

void Executor::Stop() {
  // Stopping from the background thread itself would cause a self-join deadlock
  // inside PlatformThread::Finalize(), so we assert we are on a foreign thread.
  DCHECK(!event_loop_->IsCurrent());
  // Wake the EventLoop's blocking wait and cause IsQuitting() to return true,
  // which makes RunThreadMain()'s loop exit cleanly.
  event_loop_->Stop();
  // Join the background thread; blocks until RunThreadMain() returns.
  thread_.Finalize();
}

bool Executor::IsCurrent() const {
  return event_loop_->IsCurrent();
}

void Executor::PostTask(absl::AnyInvocable<void() &&> task,
                        const Location& location) {
  // Delegate directly to the EventLoop's thread-safe task queue.
  event_loop_->PostTask(std::move(task), location);
}

void Executor::PostDelayedTask(absl::AnyInvocable<void() &&> task,
                               TimeDelta delay,
                               absl::optional<Timestamp> start_time,
                               const Location& location) {
  // Delegate to the EventLoop which handles timer scheduling internally.
  event_loop_->PostDelayedTask(std::move(task), delay, start_time, location);
}

void Executor::RunThreadMain() {
  // Associate this EventLoop with the current OS thread so that IsCurrent()
  // and similar checks work correctly from tasks running on this thread.
  event_loop_->SetCurrentThread();

  // Signal the constructing thread that the EventLoop is ready.  After this
  // point, PostTask() / PostDelayedTask() from other threads are safe.
  attached_event_.Set();

  // Drive the event loop until Stop() is called (sets IsQuitting() to true).
  // Pass PlusInfinity() as the default timeout so the loop sleeps instead of
  // busy-spinning when no tasks or I/O events are pending.
  while (!event_loop_->IsQuitting()) {
    event_loop_->RunEventLoopOnce(TimeDelta::PlusInfinity());
  }

  // Clear the thread-local current-task-queue association while still on
  // this thread.  The EventLoop destructor will run on whatever thread
  // destroys the Executor, and ~CurrentTaskQueueSetter would corrupt
  // that thread's TLS if we left the reset to the destructor.
  event_loop_->ClearCurrentThread();
}

}  // namespace base
