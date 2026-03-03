add_executable(logging_demo
  logging_demo.cc
)

target_link_libraries(logging_demo
  PRIVATE
    ${PROJECT_NAME}
)

if(MSVC)
  target_compile_options(logging_demo PRIVATE /W4 /WX)
endif()

# display the sample in a "samples" folder in IDEs that support it (e.g. Visual Studio)
set_target_properties(logging_demo PROPERTIES FOLDER "${PROJECT_NAME}/samples")
