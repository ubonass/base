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

set_target_properties(logging_demo PROPERTIES FOLDER "${PROJECT_NAME}/samples")

add_executable(type_reflect_demo
  type_reflect_demo.cc
)

target_link_libraries(type_reflect_demo
  PRIVATE
    ${PROJECT_NAME}
)

if(MSVC)
  target_compile_options(type_reflect_demo PRIVATE /W4)
endif()

# display the sample in a "samples" folder in IDEs that support it (e.g. Visual Studio)
set_target_properties(type_reflect_demo PROPERTIES FOLDER "${PROJECT_NAME}/samples")

add_executable(async_demo
  async_demo.cc
)

target_link_libraries(async_demo
  PRIVATE
    ${PROJECT_NAME}
)

if(MSVC)
  target_compile_options(async_demo PRIVATE /W4)
endif()

set_target_properties(async_demo PROPERTIES FOLDER "${PROJECT_NAME}/samples")

add_executable(microsecond_delayed_task_demo
  microsecond_delayed_task_demo.cc
)

target_link_libraries(microsecond_delayed_task_demo
  PRIVATE
    ${PROJECT_NAME}
)

if(MSVC)
  target_compile_options(microsecond_delayed_task_demo PRIVATE /W4)
endif()

set_target_properties(microsecond_delayed_task_demo PROPERTIES
  FOLDER "${PROJECT_NAME}/samples"
)

add_executable(socket_demo
  socket_demo.cc
)

target_link_libraries(socket_demo
  PRIVATE
    ${PROJECT_NAME}
)

if(MSVC)
  target_compile_options(socket_demo PRIVATE /W4)
endif()

set_target_properties(socket_demo PROPERTIES FOLDER "${PROJECT_NAME}/samples")


add_executable(time_sync_server_sample
  time_sync_server_sample.cc
)

target_link_libraries(time_sync_server_sample
  PRIVATE
    ${PROJECT_NAME}
)

if(MSVC)
  target_compile_options(time_sync_server_sample PRIVATE /W4 /wd4127)
endif()

set_target_properties(time_sync_server_sample PROPERTIES FOLDER "${PROJECT_NAME}/samples")

add_executable(time_sync_client_sample
  time_sync_client_sample.cc
)

target_link_libraries(time_sync_client_sample
  PRIVATE
    ${PROJECT_NAME}
)

if(MSVC)
  target_compile_options(time_sync_client_sample PRIVATE /W4 /wd4127)
endif()

set_target_properties(time_sync_client_sample PROPERTIES FOLDER "${PROJECT_NAME}/samples")

if (BASE_BUILD_WEBSOCKETS)

  add_executable(client_ws
    client_ws.cc
  )

  target_link_libraries(client_ws
    PRIVATE
      ${PROJECT_NAME}
  )

  if(MSVC)
    target_compile_options(client_ws PRIVATE /W4)
  endif()

  set_target_properties(client_ws PROPERTIES FOLDER "${PROJECT_NAME}/samples")


  add_executable(server_ws
    server_ws.cc
  )

  target_link_libraries(server_ws
    PRIVATE
      ${PROJECT_NAME}
  )

  if(MSVC)
    target_compile_options(server_ws PRIVATE /W4)
  endif()

  set_target_properties(server_ws PROPERTIES FOLDER "${PROJECT_NAME}/samples")

endif()
