cmake_minimum_required(VERSION 3.16)

# ---------------------------------------------------------------------------
# Standalone detection
#
# When base is consumed via add_subdirectory() the parent project already owns
# the project() declaration, language settings, and dependency setup; we skip
# those blocks here to avoid interfering with the parent configuration.
#
# When built standalone (cmake -S base -B <dir>) the block below initialises
# everything base needs to compile on its own.
# ---------------------------------------------------------------------------
project(base VERSION 1.0.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

set_property(GLOBAL PROPERTY USE_FOLDERS ON)

# gcd_helpers.m requires Objective-C compilation on Apple platforms.
if(APPLE)
  enable_language(OBJC)
endif()

# cmake/ lives alongside base/ in the repository tree.
list(APPEND CMAKE_MODULE_PATH "${CMAKE_CURRENT_SOURCE_DIR}/cmake")

# ---------------------------------------------------------------------------
# Third-party dependencies
#
# By default every dependency is built from source via FetchContent.
# Set the corresponding _EXTERNAL option to ON when the dependency is already
# provided by the build environment (e.g. system package, vcpkg, Conan, or a
# parent CMake project).  In that case the include() is skipped and CMake will
# find the pre-installed targets through the normal find_package() mechanism.
# ---------------------------------------------------------------------------
option(BASE_ABSL_EXTERNAL  "Use externally provided abseil-cpp instead of FetchContent" OFF)
if(BASE_ABSL_EXTERNAL)
  message(STATUS "[base] absl: using external installation")
else()
  include(absl)
endif()

option(BASE_FMT_EXTERNAL   "Use externally provided {fmt} instead of FetchContent"      OFF)
if(BASE_FMT_EXTERNAL)
  message(STATUS "[base] fmt: using external installation")
else()
  include(fmt)
endif()

# GTest is declared here (not inside tests/) so all subprojects share one build
# and OVERRIDE_FIND_PACKAGE takes effect project-wide before any find_package call.
option(BASE_GTEST_EXTERNAL "Use externally provided GTest instead of FetchContent"      OFF)
if(BASE_GTEST_EXTERNAL)
  message(STATUS "[base] GTest: using external installation")
endif()

# libevent is only used on non-Windows platforms (Linux / macOS).
if(NOT WIN32)
  option(BASE_LIBEVENT_EXTERNAL "Use externally provided libevent instead of FetchContent" OFF)
  if(BASE_LIBEVENT_EXTERNAL)
    message(STATUS "[base] libevent: using external installation")
  else()
    include(libevent)
  endif()
endif()

# option(BASE_BUILD_WEBSOCKETS "Build WebSocket support (zlib, BoringSSL, uWebSockets, IXWebSocket)" ON)
# if(BASE_BUILD_WEBSOCKETS)
#   option(BASE_ZLIB_EXTERNAL       "Use externally provided zlib instead of FetchContent"       OFF)
#   option(BASE_BORINGSSL_EXTERNAL  "Use externally provided BoringSSL instead of FetchContent"  OFF)
#   option(BASE_UV_EXTERNAL         "Use externally provided LIBUV instead of FetchContent"  OFF)
#   option(BASE_UWEBSOCKETS_EXTERNAL "Use externally provided uWebSockets instead of FetchContent" OFF)
#   option(BASE_IXWEBSOCKET_EXTERNAL "Use externally provided IXWebSocket instead of FetchContent" OFF)

#   if(BASE_ZLIB_EXTERNAL)
#     message(STATUS "[base] zlib: using external installation")
#   else()
#     include(zlib)
#   endif()

#   if(BASE_BORINGSSL_EXTERNAL)
#     message(STATUS "[base] BoringSSL: using external installation")
#   else()
#     include(boringssl)
#   endif()

#   if(BASE_UV_EXTERNAL)
#     message(STATUS "[base] LIBUV: using external installation")
#   else()
#     include(libuv)
#   endif()

#   if(BASE_UWEBSOCKETS_EXTERNAL)
#     message(STATUS "[base] uWebSockets: using external installation")
#   else()
#     include(uWebSockets)
#   endif()

#   if(BASE_IXWEBSOCKET_EXTERNAL)
#     message(STATUS "[base] IXWebSocket: using external installation")
#   else()
#     include(IXWebSocket)
#   endif()
# endif()

add_library(${PROJECT_NAME} STATIC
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
  hex_helper.cc
  string_utils.cc
  zero_memory.cc
  strings/string_format.cc
  strings/string_builder.cc
  sequence_checker_internal.cc
)

add_library(base::base ALIAS ${PROJECT_NAME})
target_compile_features(${PROJECT_NAME} PUBLIC cxx_std_17)

target_sources(${PROJECT_NAME} PRIVATE
  io/task_queue_base.cc
  io/executor.cc
)

if(WIN32)
  target_sources(${PROJECT_NAME} PRIVATE
    io/event_loop_win.cc
    win/windows_version.cc
    win/scoped_com_initializer.cc
  )
else()
  target_sources(${PROJECT_NAME} PRIVATE
    io/event_loop_libevent.cc
  )
endif()

# Socket and related classes are in the io/ subdirectory, but still part of the base library.
target_sources(${PROJECT_NAME} PRIVATE
  ip_address_family.cc
  ip_address.cc
  socket_address.cc
  socket.cc
)

if(APPLE)
  target_sources(${PROJECT_NAME} PRIVATE
    gcd_helpers.m
  )
  target_link_libraries(${PROJECT_NAME} PUBLIC "-framework Foundation")
endif()

target_sources(
  ${PROJECT_NAME} PRIVATE
    time_sync/time_sync_common.cc
    time_sync/time_sync_server.cc 
    time_sync/time_sync_client.cc
)


if (ANDROID) 
  target_sources(
    ${PROJECT_NAME} PRIVATE
      stacktrace/stacktrace.cc
  )
endif()

# Public headers are in this directory; consumers only need to include "base.h".
# io/ is also public so consumers can use #include "io/socket.h".
target_include_directories(${PROJECT_NAME} PUBLIC
  "${CMAKE_CURRENT_SOURCE_DIR}"
)

target_link_libraries(${PROJECT_NAME}
  PUBLIC
    fmt::fmt               # logging.h: format_string / format (public API)
    absl::strings          # checks.h: string_view, StrCat, HasAbslStringify; hex_helper.cc: escaping
    absl::span             # hex_helper.h: absl::Span<const uint8_t>
    absl::str_format       # units/time_delta.cc: absl::StrFormat
    absl::base             # mutex.h: ABSL_MUST_USE_RESULT (absl/base/attributes.h)
    absl::synchronization  # mutex.h: absl::Mutex
    absl::status           # io/socket.cc: absl::Status, absl::OkStatus, ErrnoToStatus
    absl::statusor         # io/socket.cc: absl::StatusOr
    absl::flat_hash_set    # io/socket.cc: absl::flat_hash_set
)

if(NOT WIN32)
  target_link_libraries(${PROJECT_NAME}
    PUBLIC
      event_core             # io/event_loop_libevent.cc: event_base, evtimer, etc.
      event_pthreads         # io/event_loop_libevent.cc: evthread_use_pthreads()
      absl::node_hash_map    # io/event_loop_libevent.h: RegistrationMap
  )
endif()

# if(BASE_BUILD_WEBSOCKETS)
#   target_link_libraries(${PROJECT_NAME}
#     PUBLIC
#       uWebSockets  # header-only interface; transitively pulls in uSockets, ssl, crypto, zlib
#       ixwebsocket  # IXWebSocket static lib; already links ssl/crypto via find_package(OpenSSL)
#   )
# endif()

if(MSVC)
  # NOMINMAX: prevent windows.h from defining min/max macros, which would
  # conflict with std::numeric_limits and other standard library usage.
  # PUBLIC so the definition propagates to all consumers of base.h.
  # target_compile_definitions(${PROJECT_NAME} PUBLIC NOMINMAX WIN32_LEAN_AND_MEAN)
  get_directory_property(_existing_defs COMPILE_DEFINITIONS)
  foreach(_def WIN32_LEAN_AND_MEAN NOMINMAX _ALLOW_KEYWORD_MACROS)
      if(NOT _def IN_LIST _existing_defs)
        # add_compile_definitions(${_def})
        target_compile_definitions(${PROJECT_NAME} PUBLIC ${_def})
      endif()
  endforeach()

endif()

if(MSVC)
  # Suppress MSVC warnings that are noisy but benign for this codebase.
  # /wd4127: absl triggers "conditional expression is constant" when included
  # with "..." style. Declared INTERFACE so all consumers inherit it automatically.
  target_compile_options(${PROJECT_NAME}
    PRIVATE   /W4 /wd4127 /wd4100
    INTERFACE /wd4127 /wd4100
  )

  target_link_libraries(${PROJECT_NAME} PUBLIC winmm.lib ws2_32.lib)
  
else()
  # GCC / Clang: enable common warnings and treat as errors.
  target_compile_options(${PROJECT_NAME}
    PRIVATE -Wall -Wextra -Werror -Wno-unused-parameter
  )
  if(ANDROID)
    # NDK 27+ libc++ deprecates char_traits<T> for non-standard T, which
    # triggers inside fmt. Suppress until fmt is updated.
    target_compile_options(${PROJECT_NAME} PRIVATE -Wno-deprecated-declarations)
  endif()
endif()

# display the base library in a "base" folder in IDEs that support it (e.g. Visual Studio)
set_target_properties(${PROJECT_NAME} PROPERTIES FOLDER "${PROJECT_NAME}")

# ---------------------------------------------------------------------------
# Samples: default ON when standalone, OFF when consumed as a subdirectory.
# ---------------------------------------------------------------------------
# if(PROJECT_IS_TOP_LEVEL)
#   option(BASE_BUILD_SAMPLES "Build base sample programs" ON)
# else()
#   option(BASE_BUILD_SAMPLES "Build base sample programs" OFF)
# endif()
option(BASE_BUILD_SAMPLES "Build base sample programs" ON)
if(BASE_BUILD_SAMPLES)
  add_subdirectory(samples)
endif()

# ---------------------------------------------------------------------------
# Tests: default ON when standalone, OFF when consumed as a subdirectory.
# ---------------------------------------------------------------------------
# if(PROJECT_IS_TOP_LEVEL)
#   option(BASE_BUILD_TESTS "Build base tests" ON)
# else()
#   option(BASE_BUILD_TESTS "Build base tests" OFF)
# endif()
option(BASE_BUILD_TESTS "Build base tests" ON)
if(BASE_BUILD_TESTS)
  if(BASE_GTEST_EXTERNAL)
    find_package(GTest REQUIRED)
  else()
    include(gtest)
  endif()
  add_subdirectory(tests)
endif()

# Install rules: only install this project's targets and headers (do not install
# third-party dependency targets). Use conditional checks so install works when
# some components are not built.
#
# Third-party install rules are suppressed at source:
#   absl : ABSL_ENABLE_INSTALL=OFF (cmake/absl.cmake)
#   fmt  : FMT_INSTALL=OFF         (cmake/fmt.cmake)

include(GNUInstallDirs)

if(NOT CMAKE_INSTALL_PREFIX)
  set(CMAKE_INSTALL_PREFIX "${CMAKE_BINARY_DIR}/install" CACHE PATH "Installation Prefix" FORCE)
endif()
option(BASE_ENABLE_INSTALL "Install base library targets and headers" OFF)

if(BASE_ENABLE_INSTALL)
  # Install the static library.
  install(TARGETS ${PROJECT_NAME}
    ARCHIVE DESTINATION ${CMAKE_INSTALL_LIBDIR}
    LIBRARY DESTINATION ${CMAKE_INSTALL_LIBDIR}
    RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR}
    OPTIONAL
  )

  # Install public headers, excluding internal subdirectories.
  install(DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}/"
    DESTINATION "${CMAKE_INSTALL_INCLUDEDIR}"
    FILES_MATCHING PATTERN "*.h"
    PATTERN "cmake"   EXCLUDE
    PATTERN "samples" EXCLUDE
    PATTERN "tests"   EXCLUDE
  )
else()
  message(STATUS "[base] installation suppressed by BASE_ENABLE_INSTALL=OFF")
endif()
