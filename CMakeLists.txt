cmake_minimum_required(VERSION 3.24)
project(HaniyaEngine VERSION 0.1.0 LANGUAGES C CXX)

include(CTest)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
option(HANIYA_BASE_ONLY "Build platform-independent foundation and contract tests only" OFF)
add_library(haniya_base STATIC Engine/Base/Base.cpp)
target_compile_features(haniya_base PUBLIC cxx_std_20)
target_include_directories(haniya_base PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/Engine/Base/include")
add_library(haniya_world STATIC Engine/World/World.cpp Engine/World/Clock.cpp Engine/World/Actions.cpp
  Engine/World/Simulation.cpp)
target_include_directories(haniya_world PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/Engine/World/include")
target_link_libraries(haniya_world PUBLIC haniya_base)
add_library(haniya_systems STATIC Engine/Systems/Physics.cpp Engine/Systems/Presentation.cpp Engine/Systems/Audio.cpp)
target_include_directories(haniya_systems PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/Engine/Systems/include")
target_link_libraries(haniya_systems PUBLIC haniya_world)
foreach(leaf haniya_world haniya_systems)
  if(MSVC)
    target_compile_options(${leaf} PRIVATE /W4 /permissive- /utf-8)
  else()
    target_compile_options(${leaf} PRIVATE -Wall -Wextra -Wpedantic)
  endif()
endforeach()
if(BUILD_TESTING)
  find_package(Python3 3.9 COMPONENTS Interpreter REQUIRED)
  add_executable(BaseTests Tests/Contracts/BaseTests.cpp)
  target_link_libraries(BaseTests PRIVATE haniya_base)
  add_test(NAME Base COMMAND BaseTests)
  add_executable(WorldTests Tests/Contracts/WorldTests.cpp)
  target_link_libraries(WorldTests PRIVATE haniya_world)
  add_test(NAME World COMMAND WorldTests)
  add_executable(ScheduleTests Tests/Contracts/ScheduleTests.cpp)
  target_link_libraries(ScheduleTests PRIVATE haniya_world)
  add_test(NAME Schedule COMMAND ScheduleTests)
  add_executable(SystemsTests Tests/Contracts/SystemsTests.cpp)
  target_link_libraries(SystemsTests PRIVATE haniya_systems)
  add_test(NAME Systems COMMAND SystemsTests)
  add_executable(TransportTests Tests/Contracts/TransportTests.cpp)
  target_link_libraries(TransportTests PRIVATE haniya_systems)
  add_test(NAME Transport COMMAND TransportTests)
  add_test(NAME Dependencies COMMAND Python3::Interpreter
    "${CMAKE_CURRENT_SOURCE_DIR}/Tests/Contracts/Dependencies.py")
endif()
if(HANIYA_BASE_ONLY)
  return()
endif()
include(FetchContent)
add_subdirectory(Authoring)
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
FetchContent_Declare(imgui
  URL https://codeload.github.com/ocornut/imgui/tar.gz/refs/tags/v1.91.9b-docking
  URL_HASH SHA256=466fdef9b18de15f0bb6e288e3d00ffa3d82200ec458ce5e4f724a161d9528a5)
FetchContent_MakeAvailable(json raylib lua imgui)
target_compile_definitions(raylib PRIVATE SUPPORT_FILEFORMAT_JPG=1 SUPPORT_FILEFORMAT_BMP=1
  SUPPORT_FILEFORMAT_TGA=1 SUPPORT_FILEFORMAT_FLAC=1)

add_library(editor_ui STATIC
  ${imgui_SOURCE_DIR}/imgui.cpp ${imgui_SOURCE_DIR}/imgui_draw.cpp
  ${imgui_SOURCE_DIR}/imgui_tables.cpp ${imgui_SOURCE_DIR}/imgui_widgets.cpp
  ${imgui_SOURCE_DIR}/backends/imgui_impl_opengl3.cpp)
target_include_directories(editor_ui SYSTEM PUBLIC ${imgui_SOURCE_DIR} ${imgui_SOURCE_DIR}/backends)
target_link_libraries(editor_ui PRIVATE ${CMAKE_DL_LIBS})
install(FILES "${imgui_SOURCE_DIR}/LICENSE.txt" DESTINATION licenses RENAME imgui.txt COMPONENT Editor)

# The VM, auxiliary API and the base, string, table, utf8 and math libraries. No OS, file, package
# or debug libraries; hosts remove load and file functions from the base library after opening it.
# Compiled as C++ so Lua errors unwind C++ frames instead of skipping destructors with longjmp.
set(lua_units lapi lcode lctype ldebug ldo ldump lfunc lgc llex lmem lobject
  lopcodes lparser lstate lstring ltable ltm lundump lvm lzio lauxlib lmathlib
  lbaselib lstrlib ltablib lutf8lib)
list(TRANSFORM lua_units PREPEND "${lua_SOURCE_DIR}/src/")
list(TRANSFORM lua_units APPEND ".c")
set_source_files_properties(${lua_units} PROPERTIES LANGUAGE CXX)
add_library(haniya_lua STATIC ${lua_units})
target_include_directories(haniya_lua PUBLIC "${lua_SOURCE_DIR}/src")
if(UNIX)
  target_link_libraries(haniya_lua PUBLIC m)
endif()

# R05 language trial (Docs/Decisions/D-001-GameLanguage.md). Off by default; fetches Luau.
option(HANIYA_LANGUAGE_TRIAL "Build the Lua 5.4 and Luau trial harness" OFF)
if(HANIYA_LANGUAGE_TRIAL)
  FetchContent_Declare(luau
    URL https://codeload.github.com/luau-lang/luau/tar.gz/refs/tags/0.750
    URL_HASH SHA256=a9606cd79527923a1c9fb05678e81bee8fa4b3acc7e15085b965ebfbec2bf99c)
  set(LUAU_BUILD_TESTS OFF CACHE BOOL "" FORCE)
  set(LUAU_BUILD_CLI ON CACHE BOOL "" FORCE)
  FetchContent_MakeAvailable(luau)
  add_executable(LanguageTrialLua Tests/Trials/LanguageTrial.cpp)
  target_link_libraries(LanguageTrialLua PRIVATE haniya_lua)
  add_executable(LanguageTrialLuau Tests/Trials/LanguageTrial.cpp)
  target_compile_definitions(LanguageTrialLuau PRIVATE TRIAL_LUAU)
  target_link_libraries(LanguageTrialLuau PRIVATE Luau.VM Luau.Compiler)
  target_compile_features(LanguageTrialLua PRIVATE cxx_std_20)
  target_compile_features(LanguageTrialLuau PRIVATE cxx_std_20)
endif()

# R05 game modules: Lua systems and components on the runtime world.
add_library(haniya_gameapi STATIC Engine/GameAPI/Modules.cpp)
target_include_directories(haniya_gameapi PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/Engine/GameAPI/include")
target_link_libraries(haniya_gameapi PUBLIC haniya_world)
target_link_libraries(haniya_gameapi PRIVATE haniya_lua nlohmann_json::nlohmann_json)
if(MSVC)
  target_compile_options(haniya_gameapi PRIVATE /W4 /permissive- /utf-8)
else()
  target_compile_options(haniya_gameapi PRIVATE -Wall -Wextra -Wpedantic)
endif()

if(MSVC)
  add_compile_options("$<$<COMPILE_LANGUAGE:CXX>:/utf-8;/W4;/permissive-;/MP>")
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
add_library(haniya_graphics Graphics/Viewport.cpp Graphics/Textures.cpp Graphics/RenderAssets.cpp Engine/Glb.cpp Engine/Obj.cpp)
target_link_libraries(haniya_graphics PUBLIC haniya_core raylib)

add_executable(player Apps/Player.cpp)
add_executable(assetpack Tools/AssetPack.cpp)
target_link_libraries(assetpack PRIVATE haniya_graphics haniya_audio)
add_library(haniya_operations Apps/Studio/Session.cpp Apps/Studio/Review.cpp Apps/Studio/Inbox.cpp Engine/Checks.cpp
  Apps/Projects.cpp Apps/Studio/QuickEdit.cpp Apps/Studio/Dispatch.cpp)
target_link_libraries(haniya_operations PUBLIC haniya_graphics haniya_audio)
add_library(haniya_editor Apps/Studio/Gizmo.cpp Apps/Studio/Platform.cpp Apps/Studio/Stage.cpp Apps/Studio/ProjectHub.cpp
  Apps/Studio/Ui.cpp Apps/Studio/Layout.cpp Apps/Studio/Panels.cpp Apps/Studio/HierarchyPanel.cpp
  Apps/Studio/Inspector.cpp Apps/Studio/Browser.cpp Apps/Studio/Annotation.cpp Apps/Studio/Feedback.cpp)
target_link_libraries(haniya_editor PUBLIC haniya_operations editor_ui)
if(WIN32)
  target_link_libraries(haniya_editor PRIVATE comdlg32)
endif()
add_executable(haniya Apps/Command.cpp Apps/Editor.cpp Apps/Observation.cpp Apps/Profile.cpp Apps/Checks.cpp)
target_link_libraries(player PRIVATE haniya_graphics haniya_audio)
target_link_libraries(haniya PRIVATE haniya_editor haniya_audio)
add_executable(HaniyaEngineDesktop WIN32 Apps/Launcher.cpp)
target_compile_features(HaniyaEngineDesktop PRIVATE cxx_std_20)
set_target_properties(HaniyaEngineDesktop PROPERTIES OUTPUT_NAME HaniyaEngine)
add_dependencies(HaniyaEngineDesktop haniya)
add_custom_command(TARGET HaniyaEngineDesktop POST_BUILD COMMAND ${CMAKE_COMMAND}
  "-Dexample_dir=$<TARGET_FILE_DIR:HaniyaEngineDesktop>/Examples" -P "${PROJECT_SOURCE_DIR}/Tools/Examples.cmake" VERBATIM)
install(TARGETS haniya HaniyaEngineDesktop RUNTIME DESTINATION . COMPONENT Editor)
install(CODE "
  set(example_dir \"\$ENV{DESTDIR}\${CMAKE_INSTALL_PREFIX}/Examples\")
  include(\"${PROJECT_SOURCE_DIR}/Tools/Examples.cmake\")
" COMPONENT Editor)
add_custom_command(TARGET haniya POST_BUILD COMMAND ${CMAKE_COMMAND} -E copy_if_different
  "${imgui_SOURCE_DIR}/LICENSE.txt" "$<TARGET_FILE_DIR:haniya>/imgui-license.txt")

set(HANIYA_SCENE "${PROJECT_SOURCE_DIR}/Samples/Harbor.json" CACHE FILEPATH "Scene for the standalone player")
get_filename_component(HANIYA_SCENE "${HANIYA_SCENE}" ABSOLUTE BASE_DIR "${PROJECT_SOURCE_DIR}")
find_package(Python3 3.9 COMPONENTS Interpreter REQUIRED)
set(identity "${PROJECT_BINARY_DIR}/identity")
add_custom_command(OUTPUT "${identity}/WindowIcon.hpp" "${identity}/HaniyaEngine.ico" "${identity}/HaniyaEngine.png"
  COMMAND Python3::Interpreter "${PROJECT_SOURCE_DIR}/Tools/EditorIcon.py" "${identity}"
  DEPENDS Tools/EditorIcon.py VERBATIM)
target_sources(haniya_editor PRIVATE "${identity}/WindowIcon.hpp")
target_include_directories(haniya_editor PRIVATE "${identity}")
if(WIN32)
  enable_language(RC)
  file(GENERATE OUTPUT "${identity}/window.rc" CONTENT "1 ICON \"${identity}/HaniyaEngine.ico\"\n")
  target_sources(haniya PRIVATE "${identity}/window.rc")
  target_sources(HaniyaEngineDesktop PRIVATE "${identity}/window.rc")
endif()
set(notices "${PROJECT_BINARY_DIR}/raylib-external.txt")
add_custom_command(OUTPUT "${notices}" COMMAND Python3::Interpreter
  "${PROJECT_SOURCE_DIR}/Tools/Notices.py" "${raylib_SOURCE_DIR}/src/external" "${notices}"
  DEPENDS Tools/Notices.py CMakeLists.txt VERBATIM)
add_custom_target(notices_file DEPENDS "${notices}")
add_dependencies(haniya notices_file)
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
foreach(component Editor Game)
  install(FILES LICENSE ThirdParty.md "${notices}" DESTINATION licenses COMPONENT ${component})
  install(FILES "${json_SOURCE_DIR}/LICENSE.MIT" DESTINATION licenses RENAME json.txt COMPONENT ${component})
  install(FILES "${lua_SOURCE_DIR}/src/lua.h" DESTINATION licenses RENAME lua.txt COMPONENT ${component})
  install(FILES "${raylib_SOURCE_DIR}/LICENSE" DESTINATION licenses RENAME raylib.txt COMPONENT ${component})
  install(FILES "${raylib_SOURCE_DIR}/src/external/glfw/LICENSE.md" DESTINATION licenses RENAME glfw.txt COMPONENT ${component})
endforeach()

if(BUILD_TESTING)
  add_executable(haniya_v1 Compatibility/V1/Read.cpp)
  target_link_libraries(haniya_v1 PRIVATE haniya_core)
  add_test(NAME V1Compatibility COMMAND Python3::Interpreter
    "${PROJECT_SOURCE_DIR}/Tests/CompareV1.py" $<TARGET_FILE:haniya_v1> $<TARGET_FILE:haniya>)
  # R04: the v1 example module on the new world, compared with the legacy reference runner.
  add_library(haniya_v1game STATIC Compatibility/V1/Game.cpp)
  target_link_libraries(haniya_v1game PUBLIC haniya_core haniya_systems)
  add_executable(haniya_v1next Compatibility/V1/Next.cpp)
  target_link_libraries(haniya_v1next PRIVATE haniya_v1game)
  add_test(NAME V1Game COMMAND Python3::Interpreter
    "${PROJECT_SOURCE_DIR}/Tests/CompareV1.py" $<TARGET_FILE:haniya_v1> $<TARGET_FILE:haniya_v1next>)
  add_executable(GameAPITests Tests/Contracts/GameAPITests.cpp)
  target_link_libraries(GameAPITests PRIVATE haniya_gameapi)
  add_test(NAME GameAPI COMMAND GameAPITests)
  add_executable(V1GameTests Tests/V1GameTests.cpp)
  target_link_libraries(V1GameTests PRIVATE haniya_v1game)
  add_test(NAME V1GameModule COMMAND V1GameTests "${PROJECT_SOURCE_DIR}/Samples")
  add_executable(ProjectsTests Tests/ProjectsTests.cpp)
  target_link_libraries(ProjectsTests PRIVATE haniya_operations)
  add_test(NAME Projects COMMAND ProjectsTests "${PROJECT_SOURCE_DIR}/Samples")
  add_executable(DispatchTests Tests/DispatchTests.cpp)
  target_link_libraries(DispatchTests PRIVATE haniya_operations)
  add_test(NAME Dispatch COMMAND DispatchTests)
  add_executable(ObjTests Tests/ObjTests.cpp)
  target_link_libraries(ObjTests PRIVATE haniya_graphics)
  add_test(NAME Obj COMMAND ObjTests)
  add_executable(InboxTests Tests/InboxTests.cpp)
  target_link_libraries(InboxTests PRIVATE haniya_operations)
  add_test(NAME Inbox COMMAND InboxTests)
  add_executable(StudioTests Tests/StudioTests.cpp)
  target_link_libraries(StudioTests PRIVATE haniya_editor)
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
  add_test(NAME Proposals COMMAND Python3::Interpreter ${PROJECT_SOURCE_DIR}/Tests/Proposals.py $<TARGET_FILE:haniya>)
  option(HANIYA_GRAPHICS_TESTS "Test GPU readback and picking on a desktop" OFF)
  add_test(NAME Checks COMMAND Python3::Interpreter ${PROJECT_SOURCE_DIR}/Tests/Checks.py
    $<TARGET_FILE:haniya> $<$<BOOL:${HANIYA_GRAPHICS_TESTS}>:--graphics>)
  add_test(NAME Export COMMAND Python3::Interpreter ${PROJECT_SOURCE_DIR}/Tests/Export.py
    "${PROJECT_BINARY_DIR}" "$<CONFIG>" $<$<BOOL:${HANIYA_GRAPHICS_TESTS}>:--graphics>)
  set_tests_properties(Export PROPERTIES RUN_SERIAL TRUE)
  foreach(suite Textures Models Script Audio)
    add_test(NAME ${suite} COMMAND Python3::Interpreter ${PROJECT_SOURCE_DIR}/Tests/${suite}.py
      $<TARGET_FILE:haniya> $<TARGET_FILE:assetpack> $<$<BOOL:${HANIYA_GRAPHICS_TESTS}>:--graphics>)
  endforeach()
  if(HANIYA_GRAPHICS_TESTS)
    add_test(NAME Feedback COMMAND Python3::Interpreter ${PROJECT_SOURCE_DIR}/Tests/Feedback.py $<TARGET_FILE:haniya>)
    add_executable(RotatedPicking Tests/RotatedPicking.cpp)
    target_link_libraries(RotatedPicking PRIVATE haniya_graphics)
    add_test(NAME RotatedPicking COMMAND RotatedPicking ${PROJECT_SOURCE_DIR}/Samples)
    add_executable(PanelsTests Tests/PanelsTests.cpp)
    target_link_libraries(PanelsTests PRIVATE haniya_editor)
    add_test(NAME Panels COMMAND PanelsTests ${PROJECT_SOURCE_DIR}/Samples/Harbor.json)
    add_test(NAME Culling COMMAND Python3::Interpreter ${PROJECT_SOURCE_DIR}/Tests/Culling.py
      $<TARGET_FILE:haniya>)
    add_test(NAME Graphics COMMAND Python3::Interpreter ${PROJECT_SOURCE_DIR}/Tests/Agent.py
      $<TARGET_FILE:haniya> ${PROJECT_SOURCE_DIR}/Samples/Harbor.json --graphics)
  endif()
endif()
