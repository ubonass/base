cmake_minimum_required(VERSION 3.24)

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
project(hooking VERSION 1.0.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

set_property(GLOBAL PROPERTY USE_FOLDERS ON)

# ============================================================
# Dependencies (managed via FetchContent, one file per dep)
# ============================================================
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
# GTest is declared here (not inside tests/) so all subprojects share one build
# and OVERRIDE_FIND_PACKAGE takes effect project-wide before any find_package call.

option(HOOKING_GTEST_EXTERNAL "Use externally provided GTest instead of FetchContent"      OFF)
if(HOOKING_GTEST_EXTERNAL)
  message(STATUS "[hooking] GTest: using external installation")
else()
  include(gtest)
endif()

# Zydis: x86/x64 disassembler used to locate hook sites in ByCallerFunction mode.
option(HOOKING_ZYDIS_EXTERNAL "Use externally provided Zydis instead of FetchContent" OFF)
if(HOOKING_ZYDIS_EXTERNAL)
  message(STATUS "[hooking] Zydis: using external installation")
else()
  include(zydis)
endif()

# Detours: Microsoft inline-hooking library used to apply patches in RunDetourTransaction.
option(HOOKING_DETOURS_EXTERNAL "Use externally provided Detours instead of FetchContent" OFF)
if(HOOKING_DETOURS_EXTERNAL)
  message(STATUS "[hooking] Detours: using external installation")
else()
  include(DetoursBuild)
endif()

add_library(${PROJECT_NAME} STATIC
  hooking_core.cc
)

# Public headers are in this directory; consumers only need to include "hooking_core.h".
target_include_directories(${PROJECT_NAME} PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")

target_link_libraries(${PROJECT_NAME}
  PUBLIC
    base            # 
  PRIVATE
    Zydis           # Used internally for disassembly in ByCallerFunction mode
    detours         # Used internally in RunDetourTransaction
)

# Suppress MSVC warnings that are noisy but benign for this codebase.
target_compile_options(${PROJECT_NAME} PRIVATE /W4 /WX)

# display the base library in a "base" folder in IDEs that support it (e.g. Visual Studio)
set_target_properties(${PROJECT_NAME} PROPERTIES FOLDER "${PROJECT_NAME}")


# ---------------------------------------------------------------------------
# Samples: default ON when standalone, OFF when consumed as a subdirectory.
# ---------------------------------------------------------------------------
# if(PROJECT_IS_TOP_LEVEL)
#   option(HOOKING_BUILD_SAMPLES "Build hooking sample programs" ON)
# else()
#   option(HOOKING_BUILD_SAMPLES "Build hooking sample programs" OFF)
# endif()
option(HOOKING_BUILD_SAMPLES "Build hooking sample programs" ON)
if(HOOKING_BUILD_SAMPLES)
  add_subdirectory(samples)
endif()

# ---------------------------------------------------------------------------
# Tests: default ON when standalone, OFF when consumed as a subdirectory.
# ---------------------------------------------------------------------------
# if(PROJECT_IS_TOP_LEVEL)
#   option(HOOKING_BUILD_TESTS "Build hooking tests" ON)
# else()
#   option(HOOKING_BUILD_TESTS "Build hooking tests" OFF)
# endif()
option(HOOKING_BUILD_TESTS "Build hooking tests" ON)
if(HOOKING_BUILD_TESTS)
  add_subdirectory(tests)
endif()
