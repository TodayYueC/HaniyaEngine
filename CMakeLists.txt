cmake_minimum_required(VERSION 3.24)
project(Haniya VERSION 0.1.0 LANGUAGES C CXX)

include(CTest)
include(FetchContent)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
set(CMAKE_POLICY_VERSION_MINIMUM 3.5)
set(BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
set(BUILD_SHARED_LIBS OFF CACHE BOOL "" FORCE)
set(JSON_BuildTests OFF CACHE BOOL "" FORCE)
FetchContent_Declare(json
  URL https://codeload.github.com/nlohmann/json/tar.gz/refs/tags/v3.12.0
  URL_HASH SHA256=4b92eb0c06d10683f7447ce9406cb97cd4b453be18d7279320f7b2f025c10187)
FetchContent_Declare(raylib
  URL https://codeload.github.com/raysan5/raylib/tar.gz/refs/tags/5.5
  URL_HASH SHA256=aea98ecf5bc5c5e0b789a76de0083a21a70457050ea4cc2aec7566935f5e258e)
FetchContent_Declare(lua
  URL https://www.lua.org/ftp/lua-5.4.8.tar.gz
  URL_HASH SHA256=4f18ddae154e793e46eeab727c59ef1c0c0c2b744e7b94219710d76f530629ae)
FetchContent_MakeAvailable(json raylib lua)

# Only the VM, auxiliary API and math library. No OS, file or native module libraries.
set(lua_units lapi lcode lctype ldebug ldo ldump lfunc lgc llex lmem lobject
  lopcodes lparser lstate lstring ltable ltm lundump lvm lzio lauxlib lmathlib)
list(TRANSFORM lua_units PREPEND "${lua_SOURCE_DIR}/src/")
list(TRANSFORM lua_units APPEND ".c")
add_library(haniya_lua STATIC ${lua_units})
target_include_directories(haniya_lua PUBLIC "${lua_SOURCE_DIR}/src")
if(UNIX)
  target_link_libraries(haniya_lua PUBLIC m)
endif()

if(MSVC)
  add_compile_options(/utf-8 /W4 /permissive- /MP)
else()
  add_compile_options(-Wall -Wextra -Wpedantic)
endif()
add_library(haniya_core Engine/Scene.cpp Engine/Simulation.cpp Engine/Collision.cpp
  Engine/Hierarchy.cpp Engine/Objectives.cpp Engine/Replay.cpp Engine/Script.cpp)
target_include_directories(haniya_core PUBLIC ${PROJECT_SOURCE_DIR})
target_compile_features(haniya_core PUBLIC cxx_std_20)
target_link_libraries(haniya_core PUBLIC nlohmann_json::nlohmann_json PRIVATE haniya_lua)
add_library(haniya_audio Audio/Mixer.cpp Audio/Playback.cpp)
target_link_libraries(haniya_audio PUBLIC haniya_core raylib)
add_library(haniya_graphics Graphics/Viewport.cpp Graphics/Textures.cpp Graphics/RenderAssets.cpp Engine/Glb.cpp)
target_link_libraries(haniya_graphics PUBLIC haniya_core raylib)

add_executable(player Apps/Player.cpp)
add_executable(assetpack Tools/AssetPack.cpp)
target_link_libraries(assetpack PRIVATE haniya_graphics haniya_audio)
add_library(haniya_studio Apps/Studio/Session.cpp Apps/Studio/Panels.cpp Apps/Studio/Gizmo.cpp)
target_link_libraries(haniya_studio PUBLIC haniya_graphics)
add_executable(haniya Apps/Command.cpp Apps/Editor.cpp Apps/Observation.cpp Apps/Profile.cpp)
target_link_libraries(player PRIVATE haniya_graphics haniya_audio)
target_link_libraries(haniya PRIVATE haniya_studio haniya_audio)

set(HANIYA_SCENE "${PROJECT_SOURCE_DIR}/Samples/Harbor.json" CACHE FILEPATH "Scene for the standalone player")
get_filename_component(HANIYA_SCENE "${HANIYA_SCENE}" ABSOLUTE BASE_DIR "${PROJECT_SOURCE_DIR}")
find_package(Python3 3.9 COMPONENTS Interpreter REQUIRED)
set(notices "${PROJECT_BINARY_DIR}/raylib-external.txt")
add_custom_command(OUTPUT "${notices}" COMMAND Python3::Interpreter
  "${PROJECT_SOURCE_DIR}/Tools/Notices.py" "${raylib_SOURCE_DIR}/src/external" "${notices}"
  DEPENDS Tools/Notices.py CMakeLists.txt VERBATIM)
add_custom_target(notices_file DEPENDS "${notices}")
add_dependencies(player notices_file assetpack)
install(CODE "
  set(scene \"${HANIYA_SCENE}\")
  if(DEFINED ENV{HANIYA_EXPORT_SCENE})
    set(scene \"\$ENV{HANIYA_EXPORT_SCENE}\")
  endif()
  execute_process(COMMAND \"$<TARGET_FILE:assetpack>\" \"\${scene}\"
    \"\$ENV{DESTDIR}\${CMAKE_INSTALL_PREFIX}\" COMMAND_ERROR_IS_FATAL ANY)
  file(INSTALL DESTINATION \"\${CMAKE_INSTALL_PREFIX}\" TYPE FILE RENAME scene.json FILES \"\${scene}\")
" COMPONENT Game)
install(TARGETS player RUNTIME DESTINATION . COMPONENT Game)
install(FILES LICENSE ThirdParty.md "${notices}" DESTINATION licenses COMPONENT Game)
install(FILES "${json_SOURCE_DIR}/LICENSE.MIT" DESTINATION licenses RENAME json.txt COMPONENT Game)
install(FILES "${lua_SOURCE_DIR}/src/lua.h" DESTINATION licenses RENAME lua.txt COMPONENT Game)
install(FILES "${raylib_SOURCE_DIR}/LICENSE" DESTINATION licenses RENAME raylib.txt COMPONENT Game)
install(FILES "${raylib_SOURCE_DIR}/src/external/glfw/LICENSE.md" DESTINATION licenses RENAME glfw.txt COMPONENT Game)

if(BUILD_TESTING)
  add_executable(StudioTests Tests/StudioTests.cpp)
  target_link_libraries(StudioTests PRIVATE haniya_studio)
  add_test(NAME Studio COMMAND StudioTests)
  add_executable(GlbTests Tests/GlbTests.cpp)
  target_link_libraries(GlbTests PRIVATE haniya_graphics)
  add_test(NAME Glb COMMAND GlbTests)
  foreach(suite Scene Simulation Collision Hierarchy Objectives Animation Replay ScriptState Rotation)
    add_executable(${suite}Tests Tests/${suite}Tests.cpp)
    target_link_libraries(${suite}Tests PRIVATE haniya_core)
    add_test(NAME ${suite} COMMAND ${suite}Tests)
  endforeach()
  add_test(NAME Agent COMMAND Python3::Interpreter ${PROJECT_SOURCE_DIR}/Tests/Agent.py
    $<TARGET_FILE:haniya> ${PROJECT_SOURCE_DIR}/Samples/Harbor.json)
  option(HANIYA_GRAPHICS_TESTS "Test GPU readback and picking on a desktop" OFF)
  add_test(NAME Export COMMAND Python3::Interpreter ${PROJECT_SOURCE_DIR}/Tests/Export.py
    "${PROJECT_BINARY_DIR}" "$<CONFIG>" $<$<BOOL:${HANIYA_GRAPHICS_TESTS}>:--graphics>)
  set_tests_properties(Export PROPERTIES RUN_SERIAL TRUE)
  foreach(suite Textures Models Script Audio)
    add_test(NAME ${suite} COMMAND Python3::Interpreter ${PROJECT_SOURCE_DIR}/Tests/${suite}.py
      $<TARGET_FILE:haniya> $<TARGET_FILE:assetpack> $<$<BOOL:${HANIYA_GRAPHICS_TESTS}>:--graphics>)
  endforeach()
  if(HANIYA_GRAPHICS_TESTS)
    add_executable(RotatedPicking Tests/RotatedPicking.cpp)
    target_link_libraries(RotatedPicking PRIVATE haniya_graphics)
    add_test(NAME RotatedPicking COMMAND RotatedPicking ${PROJECT_SOURCE_DIR}/Samples)
    add_executable(PanelsTests Tests/PanelsTests.cpp)
    target_link_libraries(PanelsTests PRIVATE haniya_studio)
    add_test(NAME Panels COMMAND PanelsTests ${PROJECT_SOURCE_DIR}/Samples/Harbor.json)
    add_test(NAME Culling COMMAND Python3::Interpreter ${PROJECT_SOURCE_DIR}/Tests/Culling.py
      $<TARGET_FILE:haniya>)
    add_test(NAME Graphics COMMAND Python3::Interpreter ${PROJECT_SOURCE_DIR}/Tests/Agent.py
      $<TARGET_FILE:haniya> ${PROJECT_SOURCE_DIR}/Samples/Harbor.json --graphics)
  endif()
endif()
