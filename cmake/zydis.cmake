include(FetchContent)

set(ZYDIS_BUILD_TOOLS    OFF CACHE BOOL "" FORCE)
set(ZYDIS_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
set(ZYDIS_BUILD_MAN      OFF CACHE BOOL "" FORCE)
set(ZYDIS_BUILD_DOXYGEN  OFF CACHE BOOL "" FORCE)

FetchContent_Declare(
  zydis
  GIT_REPOSITORY https://github.com/zyantific/zydis.git
  GIT_TAG        v4.1.0
  GIT_SHALLOW    TRUE
  FIND_PACKAGE_ARGS 4.1 NAMES Zydis  # use an already-provided Zydis if version >= 4.1
  EXCLUDE_FROM_ALL                   # only compile targets that are actually linked
)

FetchContent_MakeAvailable(zydis)

# ---------------------------------------------------------------------------
# Group every Zydis target into a VS solution sub-folder ("third_party/zydis").
# Only needed when Zydis is built from source (FetchContent path).
# ---------------------------------------------------------------------------
if(IS_DIRECTORY "${zydis_SOURCE_DIR}")
  function(_zydis_collect_targets out_var dir)
    get_property(_subdirs DIRECTORY "${dir}" PROPERTY SUBDIRECTORIES)
    set(_result)
    foreach(_sub IN LISTS _subdirs)
      _zydis_collect_targets(_sub_result "${_sub}")
      list(APPEND _result ${_sub_result})
    endforeach()
    get_property(_dir_targets DIRECTORY "${dir}" PROPERTY BUILDSYSTEM_TARGETS)
    list(APPEND _result ${_dir_targets})
    set(${out_var} ${_result} PARENT_SCOPE)
  endfunction()

  _zydis_collect_targets(_zydis_targets "${zydis_SOURCE_DIR}")
  foreach(_t IN LISTS _zydis_targets)
    set_target_properties("${_t}" PROPERTIES FOLDER "${PROJECT_NAME}/third_party/zydis")
  endforeach()
endif()
