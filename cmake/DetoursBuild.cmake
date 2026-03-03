# DetoursBuild.cmake
#
# Microsoft Detours does not ship a CMakeLists.txt, so we download the source
# with FetchContent and build a static library target manually.
#
# After this module is included, the imported target "detours" is available:
#   target_link_libraries(<target> PRIVATE detours)

include(FetchContent)

FetchContent_Declare(
  detours
  GIT_REPOSITORY https://github.com/microsoft/Detours.git
  GIT_TAG        v4.0.1
  GIT_SHALLOW    TRUE
)

FetchContent_GetProperties(detours)
if(NOT detours_POPULATED)
  # FetchContent_Populate is deprecated in CMake 3.30 (CMP0169).
  # We still use it here because Detours has no CMakeLists.txt and we must
  # avoid the automatic add_subdirectory() call that FetchContent_MakeAvailable
  # would trigger.  Set the policy to OLD to suppress the warning on CMake 3.30+.
  if(POLICY CMP0169)
    cmake_policy(SET CMP0169 OLD)
  endif()

  FetchContent_Populate(detours)

  add_library(detours STATIC
    "${detours_SOURCE_DIR}/src/detours.cpp"
    "${detours_SOURCE_DIR}/src/disasm.cpp"
    "${detours_SOURCE_DIR}/src/image.cpp"
    "${detours_SOURCE_DIR}/src/modules.cpp"
    "${detours_SOURCE_DIR}/src/creatwth.cpp"
    "${detours_SOURCE_DIR}/src/disolx86.cpp"
    "${detours_SOURCE_DIR}/src/disolx64.cpp"
    "${detours_SOURCE_DIR}/src/disolarm.cpp"
    "${detours_SOURCE_DIR}/src/disolarm64.cpp"
    "${detours_SOURCE_DIR}/src/disolia64.cpp"
  )

  target_include_directories(detours PUBLIC "${detours_SOURCE_DIR}/src")

  # Detours uses legacy Win32 APIs; relax warnings to avoid noisy output.
  target_compile_options(detours PRIVATE /W3 /WX-)

  set_target_properties(detours PROPERTIES
    CXX_STANDARD          17
    CXX_STANDARD_REQUIRED ON
    CXX_EXTENSIONS        OFF
    FOLDER                "${PROJECT_NAME}/third_party/detours"
  )
endif()
