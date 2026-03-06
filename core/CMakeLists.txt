cmake_minimum_required(VERSION 3.24)
project(core VERSION 1.0.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

add_library(${PROJECT_NAME} STATIC
  utility.cc
)

if(WIN32)
  target_sources(${PROJECT_NAME} PRIVATE
    pipe.cc
  )
endif()

# Consumers include as "core/env.h", so expose the parent directory.
target_include_directories(${PROJECT_NAME} PUBLIC
  "${CMAKE_CURRENT_SOURCE_DIR}/.."
)

target_link_libraries(${PROJECT_NAME}
  PUBLIC
    base                 # logging.h: logging macros, mutex.h: base::Mutex
    absl::flat_hash_map  # env.h: absl::flat_hash_map
)

if(WIN32)
  # NOMINMAX / WIN32_LEAN_AND_MEAN: propagated to all consumers.
  target_compile_definitions(${PROJECT_NAME} PUBLIC NOMINMAX WIN32_LEAN_AND_MEAN)

  # Version.lib: GetFileVersionInfoSizeA / GetFileVersionInfoA / VerQueryValueA
  # used in utility.cc, so PRIVATE.
  target_link_libraries(${PROJECT_NAME} PRIVATE Version.lib)
endif()

if(MSVC)
  target_compile_options(${PROJECT_NAME}
    PRIVATE   /W4 /WX /wd4127 /wd4100
    INTERFACE /wd4127 /wd4100
  )
else()
  target_compile_options(${PROJECT_NAME}
    PRIVATE -Wall -Wextra -Werror -Wno-unused-parameter
  )
endif()

set_target_properties(${PROJECT_NAME} PROPERTIES FOLDER "${PROJECT_NAME}")
