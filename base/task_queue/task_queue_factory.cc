#include "task_queue_factory.h"

#include <memory>

#include "macros.h"

#if defined(__OS_MACOS__) || defined(__OS_IOS__)
#include "task_queue_gcd.h"
#elif defined(__OS_WIN__)
#include "task_queue_win.h"
#else
#include "task_queue_stdlib.h"
#endif

namespace aegix::base {

std::unique_ptr<TaskQueueFactory> CreateDefaultTaskQueueFactory() {
#if defined(__OS_MACOS__) || defined(__OS_IOS__)
  return CreateTaskQueueGcdFactory();
#elif defined(__OS_WIN__)
  return CreateTaskQueueWinFactory();
#else
  return CreateTaskQueueStdlibFactory();
#endif
}

}  // namespace aegix::base