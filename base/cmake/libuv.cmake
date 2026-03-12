include(FetchContent)

FetchContent_Declare(
  libuv
  GIT_REPOSITORY https://github.com/libuv/libuv
  GIT_TAG v1.49.2
  GIT_SHALLOW ON
  EXCLUDE_FROM_ALL
)
set(LIBUV_BUILD_SHARED OFF CACHE BOOL "" FORCE)
set(LIBUV_BUILD_TESTS OFF CACHE BOOL "" FORCE)
set(LIBUV_BUILD_BENCH OFF CACHE BOOL "" FORCE)
FetchContent_MakeAvailable(libuv)
add_library(uv::uv_a ALIAS uv_a)

# ---------------------------------------------------------------------------
# Group every libuv target into a VS solution sub-folder.
# Only needed when libuv is built from source (FetchContent path).
# ---------------------------------------------------------------------------
if(IS_DIRECTORY "${libuv_SOURCE_DIR}")
  function(_libuv_collect_targets out_var dir)
    get_property(_subdirs DIRECTORY "${dir}" PROPERTY SUBDIRECTORIES)
    set(_result)
    foreach(_sub IN LISTS _subdirs)
      _libuv_collect_targets(_sub_result "${_sub}")
      list(APPEND _result ${_sub_result})
    endforeach()
    get_property(_dir_targets DIRECTORY "${dir}" PROPERTY BUILDSYSTEM_TARGETS)
    list(APPEND _result ${_dir_targets})
    set(${out_var} ${_result} PARENT_SCOPE)
  endfunction()

  _libuv_collect_targets(_libuv_targets "${libuv_SOURCE_DIR}")
  foreach(_t IN LISTS _libuv_targets)
    set_target_properties("${_t}" PROPERTIES FOLDER "${PROJECT_NAME}/third_party/libuv")
  endforeach()
endif()
