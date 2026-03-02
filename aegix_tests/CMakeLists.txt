include(FetchContent)

FetchContent_Declare(
  googletest
  URL      https://github.com/google/googletest/archive/refs/heads/main.zip
  EXCLUDE_FROM_ALL
)

# Prevent overriding the parent project's compiler/linker settings on MSVC.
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
    set_target_properties("${_t}" PROPERTIES FOLDER "third_party/googletest")
  endforeach()
endif()

# ---------------------------------------------------------------------------
# Test executable
# ---------------------------------------------------------------------------
add_executable(test_base_checks
  test_base_checks.cc
)

target_link_libraries(test_base_checks
  PRIVATE
    GTest::gtest_main  # provides main()
    aegix_base
)

add_executable(test_base_event
  test_base_event.cc
)

target_link_libraries(test_base_event
  PRIVATE
    GTest::gtest_main  # provides main()
    aegix_base
)


include(GoogleTest)

set(TEST_EXECUTABLES 
  test_base_checks
  test_base_event
)

foreach(test_executable IN LISTS TEST_EXECUTABLES)
  gtest_discover_tests(${test_executable}
      DISCOVERY_TIMEOUT 30
  )
endforeach()
