# ---------------------------------------------------------------------------
# Build GoogleTest from the FetchContent declaration in cmake/gtest.cmake.
# MakeAvailable is called here (not in gtest.cmake) so GTest is only
# downloaded and compiled when this tests/ subdirectory is actually included.
# ---------------------------------------------------------------------------
FetchContent_MakeAvailable(googletest)

# Group every GoogleTest target into a VS solution sub-folder so they don't
# clutter the top-level project list in the IDE.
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

# ---------------------------------------------------------------------------
# Test executable
# ---------------------------------------------------------------------------
add_executable(checks_test
  checks_test.cc
)

target_link_libraries(checks_test
  PRIVATE
    GTest::gtest_main  # provides main()
    ${PROJECT_NAME}
)

add_executable(event_test
  event_test.cc
)

target_link_libraries(event_test
  PRIVATE
    GTest::gtest_main  # provides main()
    ${PROJECT_NAME}
)

add_executable(task_queue_test
  task_queue_test.cc
)

target_link_libraries(task_queue_test
  PRIVATE
    GTest::gtest_main  # provides main()
    ${PROJECT_NAME}
)

add_executable(type_reflect_test
  type_reflect_test.cc
)

target_link_libraries(type_reflect_test
  PRIVATE
    GTest::gtest_main
    ${PROJECT_NAME}
)

add_executable(socket_test
  socket_test.cc
)

target_link_libraries(socket_test
  PRIVATE
    GTest::gtest_main
    ${PROJECT_NAME}
)

if(WIN32)
  target_link_libraries(socket_test PRIVATE ws2_32)
endif()

include(GoogleTest)

set(TEST_EXECUTABLES
  checks_test
  event_test
  task_queue_test
  type_reflect_test
  socket_test
)

# display the tests in a "tests" folder in IDEs that support it (e.g. Visual Studio)
set_target_properties(${TEST_EXECUTABLES} PROPERTIES FOLDER "${PROJECT_NAME}/tests")

foreach(test_executable IN LISTS TEST_EXECUTABLES)
  gtest_discover_tests(${test_executable}
      DISCOVERY_TIMEOUT 30
  )
endforeach()
