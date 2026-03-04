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
