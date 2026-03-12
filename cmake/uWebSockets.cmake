include(FetchContent)

FetchContent_Declare(
  uSockets_content
  GIT_REPOSITORY https://github.com/uNetworking/uSockets
  GIT_TAG v0.8.5
  GIT_SHALLOW ON
  GIT_SUBMODULES ""
  EXCLUDE_FROM_ALL
)
FetchContent_MakeAvailable(uSockets_content)

# Collect all .c sources, then exclude platform-specific eventing backends
file(GLOB_RECURSE SOURCES ${usockets_content_SOURCE_DIR}/src/*.c)
list(FILTER SOURCES EXCLUDE REGEX ".*/eventing/epoll_kqueue\\.c$")
list(FILTER SOURCES EXCLUDE REGEX ".*/eventing/gcd\\.c$")

# sni_tree.cpp is required for OpenSSL/BoringSSL SNI support
list(APPEND SOURCES ${usockets_content_SOURCE_DIR}/src/crypto/sni_tree.cpp)


add_library(uSockets ${SOURCES})
target_include_directories(uSockets PUBLIC
  ${usockets_content_SOURCE_DIR}/src
  ${OPENSSL_INCLUDE_DIR}
)
target_compile_definitions(uSockets PUBLIC LIBUS_USE_OPENSSL)
if(WIN32)
  # WIN32_LEAN_AND_MEAN prevents wincrypt.h (and its X509_NAME macro) from
  # being pulled in by windows.h, which would clash with BoringSSL's typedef.
  # NOMINMAX: prevent windows.h from defining min/max macros, which would
  # conflict with std::numeric_limits and other standard library usage.
  # PUBLIC so the definition propagates to all consumers of base.h.
  # target_compile_definitions(${PROJECT_NAME} PUBLIC NOMINMAX WIN32_LEAN_AND_MEAN)
  get_directory_property(_existing_defs COMPILE_DEFINITIONS)
  foreach(_def WIN32_LEAN_AND_MEAN NOMINMAX _ALLOW_KEYWORD_MACROS)
      if(NOT _def IN_LIST _existing_defs)
        # add_compile_definitions(${_def})
        target_compile_definitions(uSockets PUBLIC ${_def})
      endif()
  endforeach()
endif()
target_link_libraries(uSockets PUBLIC uv::uv_a ssl crypto)

FetchContent_Declare(
  uWebSockets_content
  GIT_REPOSITORY https://github.com/uNetworking/uWebSockets
  GIT_TAG v20.37.0
  GIT_SHALLOW ON
  GIT_SUBMODULES ""
  EXCLUDE_FROM_ALL
)
FetchContent_MakeAvailable(uWebSockets_content)
add_library(uWebSockets INTERFACE)
target_include_directories(uWebSockets INTERFACE ${uwebsockets_content_SOURCE_DIR}/src/)
target_link_libraries(uWebSockets INTERFACE uSockets zlib::zlib_a)

# ---------------------------------------------------------------------------
# Group uSockets targets into a VS solution sub-folder.
# ---------------------------------------------------------------------------
set_target_properties(uSockets PROPERTIES FOLDER "${PROJECT_NAME}/third_party/uWebSockets")

# ---------------------------------------------------------------------------
# Group uWebSockets targets into a VS solution sub-folder.
# ---------------------------------------------------------------------------
set_target_properties(uWebSockets PROPERTIES FOLDER "${PROJECT_NAME}/third_party/uWebSockets")
