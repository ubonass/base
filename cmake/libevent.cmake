include(FetchContent)

if(ANDROID)
  add_compile_definitions(_GNU_SOURCE)
  # ---- 强制 CMake 认为 Threads 存在（关键）----
  set(THREADS_PREFER_PTHREAD_FLAG ON CACHE BOOL "" FORCE)
  set(Threads_FOUND TRUE CACHE BOOL "" FORCE)
  set(CMAKE_USE_PTHREADS_INIT 1 CACHE BOOL "" FORCE)
  set(CMAKE_THREAD_LIBS_INIT "-pthread" CACHE STRING "" FORCE)

  # ---- 提供 Threads::Threads target ----
  if(NOT TARGET Threads::Threads)
    add_library(Threads::Threads INTERFACE IMPORTED)
    target_compile_options(Threads::Threads INTERFACE -pthread)
    target_link_options(Threads::Threads INTERFACE -pthread)
  endif()
endif()

# Disable libevent features we don't use.
set(EVENT__DISABLE_OPENSSL    ON  CACHE BOOL   "" FORCE)
set(EVENT__DISABLE_TESTS      ON  CACHE BOOL   "" FORCE)
set(EVENT__DISABLE_SAMPLES    ON  CACHE BOOL   "" FORCE)
set(EVENT__DISABLE_BENCHMARK  ON  CACHE BOOL   "" FORCE)
set(EVENT__DISABLE_REGRESS    ON  CACHE BOOL   "" FORCE)
set(EVENT__LIBRARY_TYPE "STATIC" CACHE INTERNAL "default compile lib to static")

# When cross-compiling, CMake's CHECK_INCLUDE_FILES can pick up headers from
# the host rather than the target sysroot.  The musl-based OpenWrt toolchain
# does not provide <sys/random.h>; force the check result so libevent's
# arc4random.c falls back to /dev/urandom.
if(CMAKE_CROSSCOMPILING)
  set(EVENT__HAVE_SYS_RANDOM_H 0 CACHE INTERNAL "" FORCE)
  set(EVENT__HAVE_GETRANDOM 0 CACHE INTERNAL "" FORCE)
endif()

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
