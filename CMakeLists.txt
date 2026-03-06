cmake_minimum_required(VERSION 3.24)
project(aegix LANGUAGES CXX)

# ============================================================
# Global C++ standard settings
# ============================================================
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)  # Disable compiler-specific extensions for portability

# Export compile_commands.json so VS Code IntelliSense can find all include
# paths (including the Windows SDK) via the CMake Tools extension.
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

# MSVC: force UTF-8 source encoding to suppress C4819 warnings caused by
# non-ASCII characters (e.g. Chinese comments) in headers.
if(MSVC)
  add_compile_options(/utf-8)
endif()

# ============================================================
# Dependencies (each managed via FetchContent in cmake/<dep>.cmake)
# ============================================================
list(APPEND CMAKE_MODULE_PATH "${CMAKE_CURRENT_SOURCE_DIR}/cmake")

include(absl)   # Google Abseil
include(fmt)    # {fmt} formatting library
include(gtest)  # Google Test

if(NOT WIN32)
  include(libevent)  # libevent I/O event loop (Linux / macOS)
endif()

# Expose the repo root as an include path so sub-projects can use
# project-relative #include paths (e.g. #include "base/logging.h").
include_directories(${CMAKE_CURRENT_SOURCE_DIR})

# ============================================================
# Subdirectories
# ============================================================

# Tell 'base' to reuse the already-fetched third-party targets instead of
# fetching its own copies, avoiding duplicate symbol errors at link time.
set(BASE_ABSL_EXTERNAL ON)
set(BASE_FMT_EXTERNAL  ON)
set(BASE_GTEST_EXTERNAL ON)
if(NOT WIN32)
  set(BASE_LIBEVENT_EXTERNAL ON)
endif()
add_subdirectory(base)

# 'hooking' is Windows-only. It also shares the top-level GTest build so
# that its test binaries don't end up with two conflicting GTest instances
# (hooking tests link against base, which already pulls in GTest).
if(WIN32)
  include(zydis)    # Zydis disassembler library
  include(DetoursBuild) # Microsoft Detours library (built from source)
  set(HOOKING_GTEST_EXTERNAL ON)
  set(HOOKING_ZYDIS_EXTERNAL ON)
  set(HOOKING_DETOURS_EXTERNAL ON)
  add_subdirectory(hooking)
  add_subdirectory(core)
  add_subdirectory(injection)
  add_subdirectory(demos)
endif()

# ============================================================
# Installation
# ============================================================
include(GNUInstallDirs)

# Default install prefix to <build_dir>/install when not explicitly set.
if(NOT CMAKE_INSTALL_PREFIX)
  set(CMAKE_INSTALL_PREFIX "${CMAKE_BINARY_DIR}/install" CACHE PATH "Installation Prefix" FORCE)
endif()

# Uncomment to install libraries/executables to the configured prefix.
# install(TARGETS ${PROJECT_NAME}
#   ARCHIVE DESTINATION ${CMAKE_INSTALL_LIBDIR}
#   LIBRARY DESTINATION ${CMAKE_INSTALL_LIBDIR}
#   RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR}
#   OPTIONAL
# )