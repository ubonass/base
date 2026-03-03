# Hook core tests using GoogleTest. Tests run the sample executable as a
# subprocess so each hook runs in an isolated process.

include(FetchContent)

FetchContent_Declare(
  googletest
  URL https://github.com/google/googletest/archive/refs/heads/main.zip
  FIND_PACKAGE_ARGS NAMES googletest 
  EXCLUDE_FROM_ALL
)

# Prevent overriding the parent project's compiler/linker settings on MSVC
set(gtest_force_shared_crt ON CACHE BOOL "" FORCE)

FetchContent_MakeAvailable(googletest)

# ---------------------------------------------------------------------------
# Group every GoogleTest target into a VS solution sub-folder.
# ---------------------------------------------------------------------------
if(IS_DIRECTORY "${googletest_SOURCE_DIR}")
  function(_gtest_collect_targets out_var dir)
    get_property(_subdirs DIRECTORY "${dir}" PROPERTY SUBDIRECTORIES)
    set(_result)
    foreach(_sub IN LISTS _subdirs)
      _gtest_collect_targets(_sub_result "${_sub}")
      list(APPEND _result ${_sub_result})
    endforeach()
    get_property(_dir_targets DIRECTORY "${dir}" PROPERTY BUILDSYSTEM_TARGETS)
    list(APPEND _result ${_dir_targets})
    set(${out_var} ${_result} PARENT_SCOPE)
  endfunction()

  _gtest_collect_targets(_gtest_targets "${googletest_SOURCE_DIR}")
  foreach(_t IN LISTS _gtest_targets)
    set_target_properties("${_t}" PROPERTIES FOLDER "${PROJECT_NAME}/third_party/googletest")
  endforeach()
endif()

add_executable(hooking_test
  hooking_test.cpp
)

target_link_libraries(hooking_test
  PRIVATE
    GTest::gtest_main
    ${PROJECT_NAME}
)

include(GoogleTest)

set(TEST_EXECUTABLES
  hooking_test
)

# display the tests in a "tests" folder in IDEs that support it (e.g. Visual Studio)
set_target_properties(${TEST_EXECUTABLES} PROPERTIES FOLDER "${PROJECT_NAME}/tests")

foreach(test_executable IN LISTS TEST_EXECUTABLES)
  gtest_discover_tests(${test_executable}
      DISCOVERY_TIMEOUT 30
  )
endforeach()
