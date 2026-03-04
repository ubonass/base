cmake_minimum_required(VERSION 3.24)
project(injection VERSION 1.0.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# injection is a Windows-only library (Win32 API + Detours).
if(NOT WIN32)
  message(FATAL_ERROR "injection only supports Windows")
endif()

add_library(${PROJECT_NAME} STATIC
  injection.cc
)

# Consumers include as "injection/injection.h", so expose the parent directory.
target_include_directories(${PROJECT_NAME} PUBLIC
  "${CMAKE_CURRENT_SOURCE_DIR}/.."
)

target_link_libraries(${PROJECT_NAME}
  PUBLIC
    base    # hex_helper.h, checks.h, macros.h, units/time_delta.h
    core    # env.h, session.h, utility.h
  PRIVATE
    absl::cleanup  # absl::Cleanup (implementation detail, not in public headers)
    detours        # DetourUpdateProcessWithDll, DetourProcessViaHelperW
    shlwapi.lib    # PathRemoveFileSpecW, PathFileExistsW
    shell32.lib    # CommandLineToArgvW
)

# NOMINMAX / WIN32_LEAN_AND_MEAN: propagated to all consumers.
target_compile_definitions(${PROJECT_NAME} PUBLIC NOMINMAX WIN32_LEAN_AND_MEAN)

if(MSVC)
  # Mark abseil include directories as system includes (/imsvc instead of /I)
  # so MSVC does not emit /W4 warnings from third-party abseil headers.
  target_include_directories(${PROJECT_NAME} SYSTEM PRIVATE
    $<TARGET_PROPERTY:absl::cleanup,INTERFACE_INCLUDE_DIRECTORIES>
  )

  target_compile_options(${PROJECT_NAME}
    PRIVATE   /W4 /WX /wd4127 /wd4100 /wd4834
    INTERFACE /wd4127 /wd4100
  )
else()
  target_compile_options(${PROJECT_NAME}
    PRIVATE -Wall -Wextra -Werror -Wno-unused-parameter
  )
endif()

set_target_properties(${PROJECT_NAME} PROPERTIES FOLDER "${PROJECT_NAME}")
