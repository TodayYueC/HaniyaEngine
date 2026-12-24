# ZIP files of finished games: written and read again by the development tools, never by players (ThirdParty.md).
FetchContent_Declare(miniz
  URL https://github.com/richgel999/miniz/releases/download/3.1.0/miniz-3.1.0.zip
  URL_HASH SHA256=f9d3e769ec5fd5583955a3c22eea457fe806be0d507805966d1a5b0410c77dda
  SOURCE_SUBDIR unused)
FetchContent_MakeAvailable(miniz)
add_library(haniya_zip STATIC "${miniz_SOURCE_DIR}/miniz.c")
target_include_directories(haniya_zip SYSTEM PUBLIC "${miniz_SOURCE_DIR}")
target_compile_definitions(haniya_zip PUBLIC MINIZ_NO_STDIO)
target_compile_options(haniya_zip PRIVATE $<IF:$<CXX_COMPILER_ID:MSVC>,/W0,-w>)
if(HANIYA_BUILD_TOOLS)
  install(FILES "${miniz_SOURCE_DIR}/LICENSE" DESTINATION licenses RENAME miniz.txt COMPONENT Tools)
endif()
