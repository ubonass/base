add_executable(hooking_sample
  hooking_sample.cc
)

target_link_libraries(hooking_sample
  PRIVATE
    ${PROJECT_NAME}
)

target_compile_options(hooking_sample PRIVATE /W4 /WX)

# display the sample in a "samples" folder in IDEs that support it (e.g. Visual Studio)
set_target_properties(hooking_sample PROPERTIES FOLDER "${PROJECT_NAME}/samples")
