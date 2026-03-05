#include "executor.h"

#include "checks.h"
#if defined(_WIN32)
#include "event_loop_win.h"
#endif

namespace base {

namespace {

std::unique_ptr<EventLoop> CreateEventLoop() {
#if defined(_WIN32)
  return std::make_unique<EventLoopWin>();
#endif
  return nullptr;
}

}  // namespace

Executor::Executor(absl::string_view queue_name, ThreadPriority priority)
    : event_loop_(CreateEventLoop()), attached_event_(false, false) {
  CHECK(event_loop_) << "Failed to create EventLoop for Executor";
  thread_ =
      PlatformThread::SpawnJoinable([this] { RunThreadMain(); }, queue_name,
                                    ThreadAttributes().SetPriority(priority));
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
  DCHECK(!event_loop_->IsCurrent());
  event_loop_->Stop();
  thread_.Finalize();
}

bool Executor::IsCurrent() const {
  return event_loop_->IsCurrent();
}

void Executor::PostTask(absl::AnyInvocable<void() &&> task,
                        const Location& location) {
  event_loop_->PostTask(std::move(task), location);
}

void Executor::PostDelayedTask(absl::AnyInvocable<void() &&> task,
                               TimeDelta delay,
                               std::optional<Timestamp> start_time,
                               const Location& location) {
  event_loop_->PostDelayedTask(std::move(task), delay, start_time, location);
}

void Executor::RunThreadMain() {
  event_loop_->SetCurrentThread();
  attached_event_.Set();
  while (!event_loop_->IsQuitting()) {
    event_loop_->RunEventLoopOnce(TimeDelta::PlusInfinity());
  }
}

}  // namespace base