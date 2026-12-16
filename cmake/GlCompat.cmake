# Included only by the explicit compatibility-player option. Keep this player
# separate from the selected player, game_package and Game install component.
include(FetchContent)
find_package(Python3 3.9 COMPONENTS Interpreter REQUIRED)
# Official glad 1 generator (MIT; Khronos notices in LICENSE). Its bundled
# registry and stdlib-only generator need neither pip nor a networked build.
FetchContent_Declare(haniya_glad
  URL https://codeload.github.com/Dav1dde/glad/tar.gz/refs/tags/v0.1.36
  URL_HASH SHA256=8470ed1b0e9fbe88e10c34770505c8a1dc8ccb78cadcf673331aaf5224f963d2
  SOURCE_SUBDIR glad/files)
FetchContent_MakeAvailable(haniya_glad)
set(glad_out "${CMAKE_CURRENT_BINARY_DIR}/gl-compat/glad")
add_custom_command(
  OUTPUT "${glad_out}/src/glad.c" "${glad_out}/include/glad/glad.h" "${glad_out}/include/KHR/khrplatform.h"
  COMMAND Python3::Interpreter -X utf8 -E -S -B -m glad --generator=c --profile=core --api=gl=3.3
    --extensions= --reproducible --no-loader "--out-path=${glad_out}"
  WORKING_DIRECTORY "${haniya_glad_SOURCE_DIR}"
  DEPENDS "${haniya_glad_SOURCE_DIR}/glad/__main__.py" "${haniya_glad_SOURCE_DIR}/glad/files/gl.xml"
  VERBATIM)
add_library(haniya_glad33 STATIC "${glad_out}/src/glad.c")
target_include_directories(haniya_glad33 PUBLIC "${glad_out}/include")

add_library(haniya_gl_compat STATIC Graphics/GlCompat.cpp)
target_include_directories(haniya_gl_compat PUBLIC "${PROJECT_SOURCE_DIR}")
target_link_libraries(haniya_gl_compat PUBLIC haniya_render haniya_platform PRIVATE SDL3::SDL3-static haniya_glad33)
add_executable(player_gl Apps/GlPlayer.cpp Apps/PlayerHud.cpp)
target_link_libraries(player_gl PRIVATE haniya_gl_compat haniya_presentation haniya_sdl_audio haniya_text SDL3::SDL3-static)
add_custom_command(TARGET player_gl POST_BUILD
  COMMAND ${CMAKE_COMMAND} -E make_directory "$<TARGET_FILE_DIR:player_gl>/fonts"
  COMMAND ${CMAKE_COMMAND} -E copy_if_different "${HANIYA_FONT_SANS}" "$<TARGET_FILE_DIR:player_gl>/fonts/NotoSans-Regular.ttf"
  VERBATIM)

install(TARGETS player_gl RUNTIME DESTINATION . COMPONENT GlPlayer EXCLUDE_FROM_ALL)
install(FILES "${HANIYA_FONT_SANS}" DESTINATION fonts COMPONENT GlPlayer EXCLUDE_FROM_ALL)
install(FILES LICENSE ThirdParty.md cmake/Noto-OFL.txt "${PROJECT_BINARY_DIR}/jsmn.txt"
  DESTINATION licenses COMPONENT GlPlayer EXCLUDE_FROM_ALL)
function(gl_player_notice path name)
  install(FILES "${path}" DESTINATION licenses RENAME "${name}.txt" COMPONENT GlPlayer EXCLUDE_FROM_ALL)
endfunction()
gl_player_notice("${haniya_glad_SOURCE_DIR}/LICENSE" glad)
gl_player_notice("${sdl3_SOURCE_DIR}/LICENSE.txt" sdl3)
gl_player_notice("${json_SOURCE_DIR}/LICENSE.MIT" json)
gl_player_notice("${lua_SOURCE_DIR}/src/lua.h" lua)
gl_player_notice("${freetype_SOURCE_DIR}/docs/FTL.TXT" freetype)
gl_player_notice("${harfbuzz_SOURCE_DIR}/COPYING" harfbuzz)
foreach(codec stb cgltf dr_libs)
  gl_player_notice("${${codec}_SOURCE_DIR}/LICENSE" "${codec}")
endforeach()

if(BUILD_TESTING)
  add_executable(GlCompatTests Tests/Contracts/GlCompatTests.cpp)
  target_link_libraries(GlCompatTests PRIVATE haniya_gl_compat)
  add_test(NAME GlCompat COMMAND GlCompatTests)
  if(HANIYA_GRAPHICS_TESTS)
    add_test(NAME GlCompatPixels COMMAND GlCompatTests --pixels)
    set_tests_properties(GlCompatPixels PROPERTIES RUN_SERIAL TRUE)
    foreach(sample Orchard Valley Glide)
      add_test(NAME GlWin${sample} COMMAND player_gl --verify-win "${PROJECT_SOURCE_DIR}/Samples/${sample}.replay.json"
        "${PROJECT_SOURCE_DIR}/Samples/${sample}.json")
      set_tests_properties(GlWin${sample} PROPERTIES RUN_SERIAL TRUE)
    endforeach()
  endif()
endif()
