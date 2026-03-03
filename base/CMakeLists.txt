add_library(base STATIC
  logging.cc
  checks.cc
  event.cc
  yield.cc
  yield_policy.cc
  platform_thread_types.cc
  platform_thread.cc
  time_utils.cc
  units/time_delta.cc
  units/timestamp.cc
  task_queue/task_queue_base.cc
  task_queue/task_queue_stdlib.cc
  task_queue/task_queue_factory.cc
)

if(WIN32)
  target_sources(base PRIVATE
    task_queue/task_queue_win.cc
  )
endif()

if(APPLE)
  target_sources(base PRIVATE
    gcd_helpers.m
    task_queue/task_queue_gcd.cc
  )
  target_link_libraries(base PUBLIC "-framework Foundation")
endif()

# Public headers are in this directory; consumers only need to include "base.h".
target_include_directories(base PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")

target_link_libraries(base
  PUBLIC
    fmt::fmt      # logging.h: format_string / format (public API)
    absl::strings # checks.h: string_view, StrCat, HasAbslStringify
    absl::str_format # units/time_delta.cc: absl::StrFormat
)

if(WIN32)
  # NOMINMAX: prevent windows.h from defining min/max macros, which would
  # conflict with std::numeric_limits and other standard library usage.
  # PUBLIC so the definition propagates to all consumers of base.h.
  target_compile_definitions(base PUBLIC NOMINMAX WIN32_LEAN_AND_MEAN)
endif()

if(MSVC)
  # Suppress MSVC warnings that are noisy but benign for this codebase.
  # /wd4127: absl triggers "conditional expression is constant" when included
  # with "..." style. Declared INTERFACE so all consumers inherit it automatically.
  target_compile_options(base
    PRIVATE   /W4 /WX /wd4127 /wd4100
    INTERFACE /wd4127 /wd4100
  )
else()
  # GCC / Clang: enable common warnings and treat as errors.
  target_compile_options(base
    PRIVATE -Wall -Wextra -Werror
  )
endif()

# display the base library in a "base" folder in IDEs that support it (e.g. Visual Studio)
set_target_properties(base PROPERTIES FOLDER "base")