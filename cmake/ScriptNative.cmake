# Compiles the scripts of a game to C for its release (Docs/Decisions/D-011-CompiledScripts.md). Only for tools.
# The headers that the C code includes, for the compiler of the computer that builds a release.
haniya_embed("${PROJECT_BINARY_DIR}/generated/NativeHeaders.inc" nativeHeaders
  quickjs.h "${quickjs_SOURCE_DIR}/quickjs.h" Abi.h "${CMAKE_CURRENT_SOURCE_DIR}/Engine/Script/Native/Abi.h"
  Inline.h "${CMAKE_CURRENT_SOURCE_DIR}/Engine/Script/Native/Inline.h")
add_library(haniya_script_native STATIC
  Engine/Script/Native/Compile.cpp
  Engine/Script/Native/Program.cpp
  Engine/Script/Native/Values.cpp
  Engine/Script/Native/Variables.cpp
  Engine/Script/Native/Calls.cpp
  Engine/Script/Native/Operators.cpp
  Engine/Script/Native/Writer.cpp
  Engine/Script/Native/Translate.cpp)
target_include_directories(haniya_script_native PUBLIC Engine/Script/Native "${quickjs_patched_dir}" PRIVATE "${PROJECT_BINARY_DIR}/generated")
target_link_libraries(haniya_script_native PUBLIC haniya_quickjs haniya_base)
target_compile_features(haniya_script_native PUBLIC cxx_std_20)
if(MSVC)
  target_compile_options(haniya_script_native PRIVATE /W4 /permissive- /utf-8)
else()
  target_compile_options(haniya_script_native PRIVATE -Wall -Wextra -Wpedantic)
endif()

if(BUILD_TESTING)
  add_executable(ScriptNativeHost Tests/Trials/Native/host.cpp)
  target_link_libraries(ScriptNativeHost PRIVATE haniya_script_native ${CMAKE_DL_LIBS})
endif()
