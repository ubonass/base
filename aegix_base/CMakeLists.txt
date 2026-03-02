add_library(aegix_base STATIC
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
)

if (WIN32)
  target_sources(aegix_base PRIVATE
    task_queue/task_queue_win.cc
  )
endif()

# Public headers are in this directory; consumers only need to include "aegix_base.h".
target_include_directories(aegix_base PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")

target_link_libraries(aegix_base
  PUBLIC
    fmt::fmt      # logging.h: format_string / format (public API)
    absl::strings # checks.h: string_view, StrCat, HasAbslStringify
    absl::str_format # units/time_delta.cc: absl::StrFormat
    absl::time    # event.h: absl::Time, absl::Duration
)

if(WIN32)
  # NOMINMAX: prevent windows.h from defining min/max macros, which would
  # conflict with std::numeric_limits and other standard library usage.
  # PUBLIC so the definition propagates to all consumers of aegix_base.h.
  target_compile_definitions(aegix_base PUBLIC NOMINMAX WIN32_LEAN_AND_MEAN)
endif()

if(MSVC)
  # Suppress MSVC warnings that are noisy but benign for this codebase.
  # /wd4127: absl triggers "conditional expression is constant" when included
  # with "..." style. Declared INTERFACE so all consumers inherit it automatically.
  target_compile_options(aegix_base
    PRIVATE   /W4 /WX /wd4127 /wd4100
    INTERFACE /wd4127 /wd4100
  )
else()
  # GCC / Clang: enable common warnings and treat as errors.
  target_compile_options(aegix_base
    PRIVATE -Wall -Wextra -Werror
  )
endif()
