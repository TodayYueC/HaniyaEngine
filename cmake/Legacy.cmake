# Legacy raylib/OpenGL renderer and optional desktop hosts (D-003). Included only
# when HANIYA_RENDER_OPENGL is ON; becomes the optional compatibility renderer in G05.
FetchContent_Declare(raylib
  URL https://codeload.github.com/raysan5/raylib/tar.gz/refs/tags/5.5
  URL_HASH SHA256=aea98ecf5bc5c5e0b789a76de0083a21a70457050ea4cc2aec7566935f5e258e)
FetchContent_MakeAvailable(raylib)
# Keep raylib's window, PNG icon loading, image export and audio stream API.
# Its stock translation units also define the codecs used by haniya_decode.
# Adapt build-tree copies only, leaving the pinned upstream files unchanged.
foreach(unit raudio rmodels rtextures)
  set(original "${raylib_SOURCE_DIR}/src/${unit}.c")
  file(READ "${original}" source)
  if(unit STREQUAL "rtextures")
    string(REPLACE "#define STB_IMAGE_IMPLEMENTATION" "" source "${source}")
    string(REPLACE "\"external/stb_image.h\"" "<stb_image.h>" source "${source}")
  else()
    string(REPLACE "#include \"config.h\"" "#include \"config.h\"
#undef SUPPORT_FILEFORMAT_GLTF
#undef SUPPORT_FILEFORMAT_OGG
#undef SUPPORT_FILEFORMAT_MP3
#undef SUPPORT_FILEFORMAT_FLAC" source "${source}")
  endif()
  set(adapted "${PROJECT_BINARY_DIR}/compat/${unit}.c")
  file(CONFIGURE OUTPUT "${adapted}" CONTENT "// Haniya: use shared CPU codecs.\n@source@" @ONLY)
  set_source_files_properties("${original}" TARGET_DIRECTORY raylib PROPERTIES HEADER_FILE_ONLY TRUE)
  target_sources(raylib PRIVATE "${adapted}")
endforeach()
target_include_directories(raylib PRIVATE "${stb_SOURCE_DIR}")
target_link_libraries(raylib "$<LINK_ONLY:haniya_codecs>")

if(HANIYA_BUILD_EDITOR OR HANIYA_BUILD_PLAYER)
  find_package(Python3 3.9 COMPONENTS Interpreter REQUIRED)
  add_library(haniya_audio Audio/Playback.cpp)
  target_link_libraries(haniya_audio PUBLIC haniya_decode raylib)
endif()
add_library(haniya_graphics Graphics/Viewport.cpp Graphics/Textures.cpp Graphics/RenderAssets.cpp)
target_link_libraries(haniya_graphics PUBLIC haniya_decode raylib)
add_library(haniya_framerender STATIC Graphics/FrameRenderer.cpp)
target_include_directories(haniya_framerender PUBLIC ${PROJECT_SOURCE_DIR})
target_link_libraries(haniya_framerender PUBLIC haniya_render PRIVATE raylib)

if(HANIYA_BUILD_PLAYER)
  add_executable(player Apps/Player.cpp)
  target_link_libraries(player PRIVATE haniya_graphics haniya_audio)
  install(TARGETS player RUNTIME DESTINATION . COMPONENT Player)
endif()

function(haniya_legacy_editor)
  include(cmake/ImGui.cmake)
  add_library(editor_ui STATIC "${imgui_SOURCE_DIR}/backends/imgui_impl_opengl3.cpp")
  target_link_libraries(editor_ui PUBLIC haniya_imgui PRIVATE ${CMAKE_DL_LIBS})
add_library(haniya_editor Apps/Studio/Gizmo.cpp Apps/Studio/Platform.cpp Apps/Studio/Stage.cpp Apps/Studio/ProjectHub.cpp
  Apps/Studio/Ui.cpp Apps/Studio/Layout.cpp Apps/Studio/Panels.cpp Apps/Studio/HierarchyPanel.cpp
  Apps/Studio/Inspector.cpp Apps/Studio/Browser.cpp Apps/Studio/Annotation.cpp Apps/Studio/Feedback.cpp)
target_link_libraries(haniya_editor PUBLIC haniya_operations editor_ui haniya_graphics haniya_audio PRIVATE haniya_feedback)
if(WIN32)
  target_link_libraries(haniya_editor PRIVATE comdlg32)
endif()
add_executable(haniya Apps/Command.cpp Apps/DesktopCommand.cpp Apps/Editor.cpp Apps/Observation.cpp Apps/Profile.cpp)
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
endfunction()
if(HANIYA_BUILD_EDITOR)
  haniya_legacy_editor()
endif()

if(HANIYA_BUILD_EDITOR OR HANIYA_BUILD_PLAYER)
set(notices "${PROJECT_BINARY_DIR}/raylib-external.txt")
add_custom_command(OUTPUT "${notices}" COMMAND Python3::Interpreter
  "${PROJECT_SOURCE_DIR}/Tools/Notices.py" "${raylib_SOURCE_DIR}/src/external" "${notices}"
  ${codec_notices}
  DEPENDS Tools/Notices.py CMakeLists.txt ${codec_notices} VERBATIM)
add_custom_target(notices_file DEPENDS "${notices}")
set(desktop_components)
if(HANIYA_BUILD_EDITOR)
  add_dependencies(haniya notices_file)
  list(APPEND desktop_components Editor)
endif()
if(HANIYA_BUILD_PLAYER)
  add_dependencies(player notices_file)
  list(APPEND desktop_components Player)
  if(TARGET assetpack)
    haniya_game_package()
    list(APPEND desktop_components Game)
  endif()
endif()
foreach(component IN LISTS desktop_components)
  install(FILES LICENSE ThirdParty.md "${notices}" DESTINATION licenses COMPONENT ${component})
  install(FILES "${json_SOURCE_DIR}/LICENSE.MIT" DESTINATION licenses RENAME json.txt COMPONENT ${component})
  install(FILES "${lua_SOURCE_DIR}/src/lua.h" DESTINATION licenses RENAME lua.txt COMPONENT ${component})
  install(FILES "${raylib_SOURCE_DIR}/LICENSE" DESTINATION licenses RENAME raylib.txt COMPONENT ${component})
  install(FILES "${raylib_SOURCE_DIR}/src/external/glfw/LICENSE.md" DESTINATION licenses RENAME glfw.txt COMPONENT ${component})
endforeach()
endif()

if(BUILD_TESTING)
  if(HANIYA_BUILD_EDITOR)
    add_executable(StudioTests Tests/StudioTests.cpp)
    target_link_libraries(StudioTests PRIVATE haniya_editor)
    add_test(NAME Studio COMMAND StudioTests)
  endif()
  # Stage 3 exit demo: two game projects run, replayed and queried; drawn when graphics tests are on.
  add_executable(Stage3DemoTests Tests/Stage3DemoTests.cpp)
  target_link_libraries(Stage3DemoTests PRIVATE haniya_gameapi haniya_framerender raylib)
  target_compile_definitions(Stage3DemoTests PRIVATE HANIYA_DEMO_OPENGL=1)
  add_test(NAME Stage3Demo COMMAND Stage3DemoTests "${PROJECT_SOURCE_DIR}/Samples" $<$<BOOL:${HANIYA_GRAPHICS_TESTS}>:--graphics>)
  if(TARGET game_package)
    add_test(NAME Export COMMAND Python3::Interpreter ${PROJECT_SOURCE_DIR}/Tests/Export.py
      "${PROJECT_BINARY_DIR}" "$<CONFIG>" ${graphics_arg})
    set_tests_properties(Export PROPERTIES RUN_SERIAL TRUE)
  endif()
  if(HANIYA_GRAPHICS_TESTS)
    add_executable(FrameRenderTests Tests/FrameRenderTests.cpp)
    target_link_libraries(FrameRenderTests PRIVATE haniya_framerender raylib)
    add_test(NAME FrameRender COMMAND FrameRenderTests)
    add_executable(RotatedPicking Tests/RotatedPicking.cpp)
    target_link_libraries(RotatedPicking PRIVATE haniya_graphics)
    add_test(NAME RotatedPicking COMMAND RotatedPicking ${PROJECT_SOURCE_DIR}/Samples)
  endif()
  if(HANIYA_GRAPHICS_TESTS AND HANIYA_BUILD_EDITOR)
    add_test(NAME Feedback COMMAND Python3::Interpreter ${PROJECT_SOURCE_DIR}/Tests/Feedback.py $<TARGET_FILE:haniya>)
    add_executable(PanelsTests Tests/PanelsTests.cpp)
    target_link_libraries(PanelsTests PRIVATE haniya_editor)
    add_test(NAME Panels COMMAND PanelsTests ${PROJECT_SOURCE_DIR}/Samples/Harbor.json)
    add_test(NAME Culling COMMAND Python3::Interpreter ${PROJECT_SOURCE_DIR}/Tests/Culling.py
      $<TARGET_FILE:haniya>)
    add_test(NAME Graphics COMMAND Python3::Interpreter ${PROJECT_SOURCE_DIR}/Tests/Agent.py
      $<TARGET_FILE:haniya> ${PROJECT_SOURCE_DIR}/Samples/Harbor.json --graphics)
  endif()
endif()
