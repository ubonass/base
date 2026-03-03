cmake_minimum_required(VERSION 3.24)
project(aegix LANGUAGES CXX)

# ============================================================
# Global settings
# ============================================================
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# Enable VS solution folders; without this CMake ignores all FOLDER properties
# and every target appears flat at the top level.
set_property(GLOBAL PROPERTY USE_FOLDERS ON)

# Enable Objective-C on Apple platforms (required for gcd_helpers.m).
if(APPLE)
  enable_language(OBJC)
endif()

# ============================================================
# Dependencies (managed via FetchContent, one file per dep)
# ============================================================
list(APPEND CMAKE_MODULE_PATH "${CMAKE_CURRENT_SOURCE_DIR}/cmake")

include(absl)
include(fmt)
if(WIN32)
  include(zydis)
  include(DetoursBuild)
endif()

# Build options for samples and tests
option(BUILD_AEGIX_SAMPLES "Build aegix_samples examples" ON)
option(BUILD_AEGIX_TESTS "Build hook_tests (requires samples)" ON)
# If tests are requested, force enable samples (tests run the sample executable).
if(BUILD_AEGIX_TESTS)
  set(BUILD_AEGIX_SAMPLES ON CACHE BOOL "Build aegix_samples examples" FORCE)
endif()

include_directories(${CMAKE_CURRENT_SOURCE_DIR})

add_subdirectory(base)

if(BUILD_AEGIX_SAMPLES)
  add_subdirectory(samples)
endif()

if(BUILD_AEGIX_TESTS)
  add_subdirectory(tests)
endif()

# Install rules: only install this project's targets and headers (do not install
# third-party dependency targets). Use conditional checks so install works when
# some components are not built.

include(GNUInstallDirs)

if(NOT CMAKE_INSTALL_PREFIX)
  set(CMAKE_INSTALL_PREFIX "${CMAKE_BINARY_DIR}/install" CACHE PATH "Installation Prefix" FORCE)
endif()

# Install libraries and archives
install(TARGETS base 
  ARCHIVE DESTINATION ${CMAKE_INSTALL_LIBDIR}
  LIBRARY DESTINATION ${CMAKE_INSTALL_LIBDIR}
  RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR}
  OPTIONAL
)