# Changes to scenes, for commands, the preview and editors alike. Development only: players never link it.
add_library(haniya_scene_operations STATIC
  Engine/Operations/Document.cpp
  Engine/Operations/SceneEditor.cpp
  Engine/Operations/Edits.cpp
  Engine/Operations/Requests.cpp)
target_include_directories(haniya_scene_operations PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/Engine/Operations/include")
target_link_libraries(haniya_scene_operations PUBLIC haniya_runtime PRIVATE haniya_authoring nlohmann_json::nlohmann_json)
if(MSVC)
  target_compile_options(haniya_scene_operations PRIVATE /W4 /permissive- /utf-8)
else()
  target_compile_options(haniya_scene_operations PRIVATE -Wall -Wextra -Wpedantic)
endif()

if(BUILD_TESTING)
  foreach(test SceneEditor GltfWrite)
    add_executable(${test}Tests Tests/Contracts/${test}Tests.cpp)
    target_link_libraries(${test}Tests PRIVATE haniya_scene_operations nlohmann_json::nlohmann_json)
    if(MSVC)
      target_compile_options(${test}Tests PRIVATE /W4 /permissive- /utf-8)
    endif()
    add_test(NAME ${test} COMMAND ${test}Tests)
  endforeach()
endif()
