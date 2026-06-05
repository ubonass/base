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

add_executable(executor_test
  executor_test.cc
)

target_link_libraries(executor_test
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
  executor_test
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
