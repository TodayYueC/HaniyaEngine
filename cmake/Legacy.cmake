# Legacy raylib/OpenGL renderer, Dear ImGui editor, player and asset tools (D-003). Included only
# when HANIYA_RENDER_OPENGL is ON; becomes the optional compatibility renderer in G05.
FetchContent_Declare(raylib
  URL https://codeload.github.com/raysan5/raylib/tar.gz/refs/tags/5.5
  URL_HASH SHA256=aea98ecf5bc5c5e0b789a76de0083a21a70457050ea4cc2aec7566935f5e258e)
FetchContent_Declare(imgui
  URL https://codeload.github.com/ocornut/imgui/tar.gz/refs/tags/v1.91.9b-docking
  URL_HASH SHA256=466fdef9b18de15f0bb6e288e3d00ffa3d82200ec458ce5e4f724a161d9528a5)
FetchContent_MakeAvailable(raylib imgui)
target_compile_definitions(raylib PRIVATE SUPPORT_FILEFORMAT_JPG=1 SUPPORT_FILEFORMAT_BMP=1
  SUPPORT_FILEFORMAT_TGA=1 SUPPORT_FILEFORMAT_FLAC=1)

add_library(editor_ui STATIC
  ${imgui_SOURCE_DIR}/imgui.cpp ${imgui_SOURCE_DIR}/imgui_draw.cpp
  ${imgui_SOURCE_DIR}/imgui_tables.cpp ${imgui_SOURCE_DIR}/imgui_widgets.cpp
  ${imgui_SOURCE_DIR}/backends/imgui_impl_opengl3.cpp)
target_include_directories(editor_ui SYSTEM PUBLIC ${imgui_SOURCE_DIR} ${imgui_SOURCE_DIR}/backends)
target_link_libraries(editor_ui PRIVATE ${CMAKE_DL_LIBS})
install(FILES "${imgui_SOURCE_DIR}/LICENSE.txt" DESTINATION licenses RENAME imgui.txt COMPONENT Editor)

add_library(haniya_audio Audio/Mixer.cpp Audio/Playback.cpp)
target_link_libraries(haniya_audio PUBLIC haniya_core raylib)
add_library(haniya_graphics Graphics/Viewport.cpp Graphics/Textures.cpp Graphics/RenderAssets.cpp Engine/Glb.cpp Engine/Obj.cpp)
target_link_libraries(haniya_graphics PUBLIC haniya_core haniya_assets raylib)
add_library(haniya_modelimport STATIC Graphics/ModelImport.cpp)
target_link_libraries(haniya_modelimport PUBLIC haniya_render PRIVATE haniya_graphics)
target_include_directories(haniya_modelimport PUBLIC ${PROJECT_SOURCE_DIR})
add_library(haniya_framerender STATIC Graphics/FrameRenderer.cpp)
target_include_directories(haniya_framerender PUBLIC ${PROJECT_SOURCE_DIR})
target_link_libraries(haniya_framerender PUBLIC haniya_render PRIVATE raylib)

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
  set(dependencies)
  if(DEFINED ENV{HANIYA_EXPORT_DEPENDENCIES})
    set(dependencies \"\$ENV{HANIYA_EXPORT_DEPENDENCIES}\")
  endif()
  execute_process(COMMAND \"$<TARGET_FILE:assetpack>\" \"\${scene}\"
    \"\$ENV{DESTDIR}\${CMAKE_INSTALL_PREFIX}\" \${dependencies} COMMAND_ERROR_IS_FATAL ANY)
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
  add_test(NAME V1Game COMMAND Python3::Interpreter
    "${PROJECT_SOURCE_DIR}/Tests/CompareV1.py" $<TARGET_FILE:haniya_v1> $<TARGET_FILE:haniya_v1next>)
  add_executable(StreetTests Tests/Contracts/StreetTests.cpp)
  target_link_libraries(StreetTests PRIVATE haniya_gameapi haniya_modelimport)
  add_test(NAME Street COMMAND StreetTests "${CMAKE_CURRENT_SOURCE_DIR}/Samples")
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
  add_test(NAME Agent COMMAND Python3::Interpreter ${PROJECT_SOURCE_DIR}/Tests/Agent.py
    $<TARGET_FILE:haniya> ${PROJECT_SOURCE_DIR}/Samples/Harbor.json)
  add_test(NAME Proposals COMMAND Python3::Interpreter ${PROJECT_SOURCE_DIR}/Tests/Proposals.py $<TARGET_FILE:haniya>)
  # Stage 3 exit demo: two game projects run, replayed and queried; drawn when graphics tests are on.
  add_executable(Stage3DemoTests Tests/Stage3DemoTests.cpp)
  target_link_libraries(Stage3DemoTests PRIVATE haniya_gameapi haniya_framerender raylib)
  target_compile_definitions(Stage3DemoTests PRIVATE HANIYA_DEMO_OPENGL=1)
  add_test(NAME Stage3Demo COMMAND Stage3DemoTests "${PROJECT_SOURCE_DIR}/Samples" $<$<BOOL:${HANIYA_GRAPHICS_TESTS}>:--graphics>)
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
    add_executable(FrameRenderTests Tests/FrameRenderTests.cpp)
    target_link_libraries(FrameRenderTests PRIVATE haniya_framerender raylib)
    add_test(NAME FrameRender COMMAND FrameRenderTests)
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
