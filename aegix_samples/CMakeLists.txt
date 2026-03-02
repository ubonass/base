add_executable(logging_demo
  logging_demo.cc
)

target_link_libraries(logging_demo
  PRIVATE
    aegix_base
)

target_compile_options(logging_demo PRIVATE /W4 /WX)
