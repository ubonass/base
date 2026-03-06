cmake_minimum_required(VERSION 3.24)
project(demos VERSION 1.0.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# ---- pipe_server_demo -------------------------------------------------------

add_executable(pipe_server_demo
  pipe_server_demo.cc
)

target_link_libraries(pipe_server_demo
  PRIVATE
    core
)

# ---- pipe_client_demo -------------------------------------------------------

add_executable(pipe_client_demo
  pipe_client_demo.cc
)

target_link_libraries(pipe_client_demo
  PRIVATE
    core
)

# ---- Folder grouping in IDE -------------------------------------------------

set_target_properties(pipe_server_demo pipe_client_demo
  PROPERTIES FOLDER "demos"
)

if(MSVC)
  target_compile_options(pipe_server_demo PRIVATE /W4 /wd4100)
  target_compile_options(pipe_client_demo PRIVATE /W4 /wd4100)
else()
  target_compile_options(pipe_server_demo PRIVATE -Wall -Wextra -Wno-unused-parameter)
  target_compile_options(pipe_client_demo PRIVATE -Wall -Wextra -Wno-unused-parameter)
endif()
