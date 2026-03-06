include(FetchContent)

# Disable libevent features we don't use.
set(EVENT__DISABLE_OPENSSL    ON  CACHE BOOL   "" FORCE)
set(EVENT__DISABLE_TESTS      ON  CACHE BOOL   "" FORCE)
set(EVENT__DISABLE_SAMPLES    ON  CACHE BOOL   "" FORCE)
set(EVENT__DISABLE_BENCHMARK  ON  CACHE BOOL   "" FORCE)
set(EVENT__DISABLE_REGRESS    ON  CACHE BOOL   "" FORCE)

FetchContent_Declare(
  libevent
  GIT_REPOSITORY https://github.com/libevent/libevent.git
  GIT_TAG        release-2.1.12-stable
  GIT_SHALLOW    TRUE
  EXCLUDE_FROM_ALL
)

FetchContent_MakeAvailable(libevent)

# ---------------------------------------------------------------------------
# Group every libevent target into a VS solution sub-folder so they don't
# clutter the top-level project list.
# Only needed when libevent is built from source (FetchContent path).
# ---------------------------------------------------------------------------
if(IS_DIRECTORY "${libevent_SOURCE_DIR}")
  function(_libevent_collect_targets out_var dir)
    get_property(_subdirs DIRECTORY "${dir}" PROPERTY SUBDIRECTORIES)
    set(_result)
    foreach(_sub IN LISTS _subdirs)
      _libevent_collect_targets(_sub_result "${_sub}")
      list(APPEND _result ${_sub_result})
    endforeach()
    get_property(_dir_targets DIRECTORY "${dir}" PROPERTY BUILDSYSTEM_TARGETS)
    list(APPEND _result ${_dir_targets})
    set(${out_var} ${_result} PARENT_SCOPE)
  endfunction()

  _libevent_collect_targets(_libevent_targets "${libevent_SOURCE_DIR}")
  foreach(_t IN LISTS _libevent_targets)
    set_target_properties("${_t}" PROPERTIES FOLDER "${PROJECT_NAME}/third_party/libevent")
  endforeach()
endif()
