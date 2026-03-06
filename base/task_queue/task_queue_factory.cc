#include "task_queue_factory.h"

#include <memory>

// clang-format off
#include "macros.h"
// clang-format on

#if defined(__OS_MACOS__) || defined(__OS_IOS__)
#include "task_queue_gcd.h"
#elif defined(__OS_WIN__)
#include "task_queue_win.h"
#else
#include "task_queue_stdlib.h"
#endif

namespace base {

std::unique_ptr<TaskQueueFactory> CreateDefaultTaskQueueFactory() {
#if defined(__OS_MACOS__) || defined(__OS_IOS__)
  return CreateTaskQueueGcdFactory();
#elif defined(__OS_WIN__)
  return CreateTaskQueueWinFactory();
#else
  return CreateTaskQueueStdlibFactory();
#endif
}

}  // namespace base