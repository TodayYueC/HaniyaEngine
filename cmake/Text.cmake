# D-005: fonts, shaping and SDF glyphs for haniya_text. FreeType and HarfBuzz are built from
# pinned sources with every optional dependency off; the default fonts (SIL OFL 1.1) are fetched
# as single files and never committed.
FetchContent_Declare(freetype
  URL https://codeload.github.com/freetype/freetype/tar.gz/refs/tags/VER-2-15-0
  URL_HASH SHA256=87c7f1f8699b91e89f773f7dcfa505b044e1dae67f62a55d4e29c3afdcac4fb8)
FetchContent_Declare(harfbuzz
  URL https://codeload.github.com/harfbuzz/harfbuzz/tar.gz/refs/tags/15.2.0
  URL_HASH SHA256=4e0a74d85b38a5ade5e4556e00d07fbfb9fa6b0ef24816949d46518fea89e2df)
FetchContent_Declare(noto_sans
  URL https://raw.githubusercontent.com/notofonts/notofonts.github.io/0e03236297f1d4827976821753e93efc2bce365a/fonts/NotoSans/hinted/ttf/NotoSans-Regular.ttf
      https://cdn.jsdelivr.net/gh/notofonts/notofonts.github.io@0e03236297f1d4827976821753e93efc2bce365a/fonts/NotoSans/hinted/ttf/NotoSans-Regular.ttf
  URL_HASH SHA256=478c558ea716033cd60c03438f628dfa75694dcf6b5f6d505a2f05fd2b4f3823
  DOWNLOAD_NO_EXTRACT TRUE
  SOURCE_SUBDIR unused)
FetchContent_Declare(noto_sans_sc
  URL https://raw.githubusercontent.com/notofonts/noto-cjk/Sans2.004/Sans/SubsetOTF/SC/NotoSansSC-Regular.otf
      https://cdn.jsdelivr.net/gh/notofonts/noto-cjk@Sans2.004/Sans/SubsetOTF/SC/NotoSansSC-Regular.otf
  URL_HASH SHA256=faa6c9df652116dde789d351359f3d7e5d2285a2b2a1f04a2d7244df706d5ea9
  DOWNLOAD_NO_EXTRACT TRUE
  SOURCE_SUBDIR unused)
foreach(off FT_DISABLE_ZLIB FT_DISABLE_BZIP2 FT_DISABLE_PNG FT_DISABLE_HARFBUZZ FT_DISABLE_BROTLI)
  set(${off} ON CACHE BOOL "" FORCE)
endforeach()
set(FT_ENABLE_ERROR_STRINGS OFF CACHE BOOL "" FORCE)
foreach(off HB_HAVE_FREETYPE HB_HAVE_GLIB HB_HAVE_ICU HB_HAVE_GOBJECT HB_HAVE_INTROSPECTION HB_BUILD_SUBSET HB_BUILD_UTILS
            HB_BUILD_TESTS HB_HAVE_CAIRO HB_HAVE_CHAFA HB_BUILD_RASTER HB_BUILD_VECTOR HB_BUILD_GPU)
  set(${off} OFF CACHE BOOL "" FORCE)
endforeach()
# Their test suites stay out of ours.
set(haniya_testing ${BUILD_TESTING})
set(BUILD_TESTING OFF)
FetchContent_MakeAvailable(freetype harfbuzz noto_sans noto_sans_sc)
set(BUILD_TESTING ${haniya_testing})
foreach(third freetype harfbuzz)
  if(MSVC)
    target_compile_options(${third} PRIVATE /W0)
  else()
    target_compile_options(${third} PRIVATE -w)
  endif()
endforeach()
set(HANIYA_FONT_SANS "${noto_sans_SOURCE_DIR}/NotoSans-Regular.ttf")
set(HANIYA_FONT_SANS_SC "${noto_sans_sc_SOURCE_DIR}/NotoSansSC-Regular.otf")
install(FILES "${HANIYA_FONT_SANS}" "${HANIYA_FONT_SANS_SC}" DESTINATION fonts COMPONENT Editor)
install(FILES "${CMAKE_CURRENT_LIST_DIR}/Noto-OFL.txt" DESTINATION licenses COMPONENT Editor)
install(FILES "${freetype_SOURCE_DIR}/docs/FTL.TXT" DESTINATION licenses RENAME freetype.txt COMPONENT Editor)
install(FILES "${harfbuzz_SOURCE_DIR}/COPYING" DESTINATION licenses RENAME harfbuzz.txt COMPONENT Editor)

add_library(haniya_text STATIC Engine/Text/Text.cpp Engine/Text/Distance.cpp Engine/Text/Shaping.cpp Engine/Text/Labels.cpp)
target_include_directories(haniya_text PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/Engine/Text/include")
target_link_libraries(haniya_text PUBLIC haniya_render PRIVATE freetype harfbuzz)
if(MSVC)
  target_compile_options(haniya_text PRIVATE /W4 /permissive- /utf-8)
else()
  target_compile_options(haniya_text PRIVATE -Wall -Wextra -Wpedantic)
endif()

if(BUILD_TESTING)
  add_executable(TextTests Tests/Contracts/TextTests.cpp)
  target_link_libraries(TextTests PRIVATE haniya_text freetype)
  target_include_directories(TextTests PRIVATE Engine/Text)
  target_compile_definitions(TextTests PRIVATE "HANIYA_FONT_SANS=\"${HANIYA_FONT_SANS}\"" "HANIYA_FONT_SANS_SC=\"${HANIYA_FONT_SANS_SC}\"")
  add_test(NAME Text COMMAND TextTests)
endif()
