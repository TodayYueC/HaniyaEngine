# M1-C: v2 project manifest & runtime session (device-free, links haniya_script + haniya_systems).
add_library(haniya_runtime STATIC
  Engine/Runtime/Project.cpp
  Engine/Runtime/Packages.cpp
  Engine/Runtime/Session.cpp
  Engine/Runtime/Scene.cpp
  Engine/Runtime/Placement.cpp
  Engine/Runtime/PlacedParts.cpp
  Engine/Runtime/PlacedScenes.cpp
  Engine/Runtime/OpenScenes.cpp
  Engine/Runtime/PlacedFields.cpp
  Engine/Runtime/PlacedQueries.cpp
  Engine/Runtime/Take.cpp
  Engine/Runtime/SessionReplay.cpp
  Engine/Runtime/SessionScenes.cpp
  Engine/Runtime/ActionMap.cpp
  Engine/Runtime/InputCodec.cpp
  Engine/Runtime/ArrivalCodec.cpp
  Engine/Runtime/UserFiles.cpp
  Engine/Runtime/Limits.cpp)
target_include_directories(haniya_runtime PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/Engine/Runtime/include")
target_link_libraries(haniya_runtime PUBLIC haniya_script haniya_extensions haniya_systems haniya_import haniya_schema)
target_link_libraries(haniya_runtime PRIVATE haniya_net nlohmann_json::nlohmann_json)
if(MSVC)
  target_compile_options(haniya_runtime PRIVATE /W4 /permissive- /utf-8)
else()
  target_compile_options(haniya_runtime PRIVATE -Wall -Wextra -Wpedantic)
endif()

if(BUILD_TESTING)
  add_executable(RuntimeTests Tests/Contracts/RuntimeTests.cpp)
  target_link_libraries(RuntimeTests PRIVATE haniya_runtime)
  add_test(NAME V2Runtime COMMAND RuntimeTests)
  add_executable(PackageRuleTests Tests/Contracts/PackageRuleTests.cpp)
  target_link_libraries(PackageRuleTests PRIVATE haniya_runtime)
  if(MSVC)
    target_compile_options(PackageRuleTests PRIVATE /W4 /permissive- /utf-8)
  endif()
  add_test(NAME PackageRules COMMAND PackageRuleTests)
  add_executable(ControlTests Tests/Contracts/ControlTests.cpp)
  target_link_libraries(ControlTests PRIVATE haniya_runtime)
  if(MSVC)
    target_compile_options(ControlTests PRIVATE /W4 /permissive- /utf-8)
  endif()
  add_test(NAME Controls COMMAND ControlTests)
  add_executable(OutsideTests Tests/Contracts/OutsideTests.cpp Tests/Contracts/TaskTests.cpp)
  target_link_libraries(OutsideTests PRIVATE haniya_runtime)
  if(MSVC)
    target_compile_options(OutsideTests PRIVATE /W4 /permissive- /utf-8)
  endif()
  add_test(NAME Outside COMMAND OutsideTests)
  add_executable(NetTests Tests/Contracts/NetTests.cpp)
  target_link_libraries(NetTests PRIVATE haniya_runtime)
  if(MSVC)
    target_compile_options(NetTests PRIVATE /W4 /permissive- /utf-8)
  endif()
  add_test(NAME Net COMMAND Python3::Interpreter "${PROJECT_SOURCE_DIR}/Tests/Net.py" $<TARGET_FILE:NetTests>)
  add_executable(SceneFileTests Tests/Contracts/SceneFileTests.cpp)
  target_link_libraries(SceneFileTests PRIVATE haniya_runtime haniya_authoring nlohmann_json::nlohmann_json)
  if(MSVC)
    target_compile_options(SceneFileTests PRIVATE /W4 /permissive- /utf-8)
  endif()
  add_test(NAME SceneFiles COMMAND SceneFileTests)
  add_executable(OpenSceneTests Tests/Contracts/OpenSceneTests.cpp)
  target_link_libraries(OpenSceneTests PRIVATE haniya_runtime nlohmann_json::nlohmann_json)
  if(MSVC)
    target_compile_options(OpenSceneTests PRIVATE /W4 /permissive- /utf-8)
  endif()
  add_test(NAME OpenScenes COMMAND OpenSceneTests)
  add_executable(StaticSceneTests Tests/Contracts/StaticSceneTests.cpp)
  target_link_libraries(StaticSceneTests PRIVATE haniya_runtime nlohmann_json::nlohmann_json)
  if(MSVC)
    target_compile_options(StaticSceneTests PRIVATE /W4 /permissive- /utf-8)
  endif()
  add_test(NAME StaticScenes COMMAND StaticSceneTests)
endif()
