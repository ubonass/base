include(FetchContent)

FetchContent_Declare(
  ixwebsocket
  GIT_REPOSITORY https://github.com/machinezone/IXWebSocket
  GIT_TAG v11.4.5
  GIT_SHALLOW ON
  EXCLUDE_FROM_ALL
)
set(USE_TLS             ON  CACHE BOOL "" FORCE)
set(USE_OPEN_SSL        ON  CACHE BOOL "" FORCE)
set(USE_MBED_TLS        OFF CACHE BOOL "" FORCE)
set(USE_WS              OFF CACHE BOOL "" FORCE)
set(IXWEBSOCKET_INSTALL OFF CACHE BOOL "" FORCE)
set(CMAKE_CXX_STANDARD 17 CACHE STRING "" FORCE)
FetchContent_MakeAvailable(ixwebsocket)
set_target_properties(ixwebsocket PROPERTIES CXX_STANDARD 17 CXX_STANDARD_REQUIRED ON)

# ---------------------------------------------------------------------------
# Group every IXWebSocket target into a VS solution sub-folder.
# Only needed when IXWebSocket is built from source (FetchContent path).
# ---------------------------------------------------------------------------
if(IS_DIRECTORY "${ixwebsocket_SOURCE_DIR}")
  function(_ixwebsocket_collect_targets out_var dir)
    get_property(_subdirs DIRECTORY "${dir}" PROPERTY SUBDIRECTORIES)
    set(_result)
    foreach(_sub IN LISTS _subdirs)
      _ixwebsocket_collect_targets(_sub_result "${_sub}")
      list(APPEND _result ${_sub_result})
    endforeach()
    get_property(_dir_targets DIRECTORY "${dir}" PROPERTY BUILDSYSTEM_TARGETS)
    list(APPEND _result ${_dir_targets})
    set(${out_var} ${_result} PARENT_SCOPE)
  endfunction()

  _ixwebsocket_collect_targets(_ixwebsocket_targets "${ixwebsocket_SOURCE_DIR}")
  foreach(_t IN LISTS _ixwebsocket_targets)
    set_target_properties("${_t}" PROPERTIES FOLDER "${PROJECT_NAME}/third_party/IXWebSocket")
  endforeach()
endif()
