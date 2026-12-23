# M1-B: v2 TypeScript runtime host (QuickJS-ng v0.18.0 + Engine/Script).
# Compiled with only the 4 core C files (no quickjs-libc.c) so the VM has zero OS/FS access.
include(CheckCCompilerFlag)
FetchContent_Declare(quickjs
  URL https://codeload.github.com/quickjs-ng/quickjs/tar.gz/refs/tags/v0.18.0
  URL_HASH SHA256=28bcd89aa3683fd2a946537e5ce3f11cc46b5cbf3383c7561aaef3df5ff9f1dd
  SOURCE_SUBDIR unused)
FetchContent_MakeAvailable(quickjs)

set(qjs_core_sources
  "${quickjs_SOURCE_DIR}/dtoa.c"
  "${quickjs_SOURCE_DIR}/libregexp.c"
  "${quickjs_SOURCE_DIR}/libunicode.c"
  "${quickjs_SOURCE_DIR}/quickjs.c")
add_library(haniya_quickjs STATIC ${qjs_core_sources})
set_target_properties(haniya_quickjs PROPERTIES
  C_STANDARD 11
  C_STANDARD_REQUIRED ON
  C_EXTENSIONS ON)
target_include_directories(haniya_quickjs PUBLIC "${quickjs_SOURCE_DIR}")
target_compile_definitions(haniya_quickjs PRIVATE QUICKJS_NG_BUILD _GNU_SOURCE)
if(WIN32)
  target_compile_definitions(haniya_quickjs PRIVATE WIN32_LEAN_AND_MEAN _WIN32_WINNT=0x0601)
endif()
if(MSVC)
  target_compile_options(haniya_quickjs PRIVATE /W0)
  check_c_compiler_flag(/experimental:c11atomics HANIYA_MSVC_C11_ATOMICS)
  if(HANIYA_MSVC_C11_ATOMICS)
    target_compile_options(haniya_quickjs PRIVATE /experimental:c11atomics)
  endif()
else()
  target_compile_options(haniya_quickjs PRIVATE -w -funsigned-char)
  find_package(Threads REQUIRED)
  target_link_libraries(haniya_quickjs PRIVATE m Threads::Threads)
endif()

# The JavaScript half of @haniya/engine becomes byte arrays, so players need no extra files.
set(script_library "")
set(script_library_list "")
foreach(name Vector Spatial Random Canvas Geometry Asset Testing)
  set(source "${CMAKE_CURRENT_SOURCE_DIR}/Engine/Script/Lib/${name}.js")
  set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${source}")
  file(READ "${source}" bytes HEX)
  string(REPLACE "0d0a" "0a" bytes "${bytes}")
  string(REGEX REPLACE "([0-9a-f][0-9a-f])" "0x\\1," bytes "${bytes}")
  string(APPEND script_library "constexpr unsigned char library${name}[] = {${bytes}0};\n")
  string(APPEND script_library_list "    {\"@haniya/engine/${name}.js\", library${name}, sizeof(library${name}) - 1},\n")
endforeach()
file(CONFIGURE OUTPUT "${PROJECT_BINARY_DIR}/generated/ScriptLibrary.inc" CONTENT
"// Generated from Engine/Script/Lib by cmake/Script.cmake.
#include <cstddef>
namespace {
${script_library}constexpr struct { const char* name; const unsigned char* code; std::size_t size; } librarySources[] = {
${script_library_list}};
}
" @ONLY)

add_library(haniya_script STATIC
  Engine/Script/Handles.cpp
  Engine/Script/TypedPool.cpp
  Engine/Script/Runtime.cpp
  Engine/Script/Limits.cpp
  Engine/Script/CoreColumns.cpp
  Engine/Script/ComponentAccess.cpp
  Engine/Script/Events.cpp
  Engine/Script/Release.cpp
  Engine/Script/Query.cpp
  Engine/Script/QueryCommit.cpp
  Engine/Script/Register.cpp
  Engine/Script/CoreComponents.cpp
  Engine/Script/Commands.cpp
  Engine/Script/HostCalls.cpp
  Engine/Script/InputApi.cpp
  Engine/Script/InputNames.cpp
  Engine/Script/ActionApi.cpp
  Engine/Script/DevApi.cpp
  Engine/Script/Testing.cpp
  Engine/Script/SourceMap.cpp
  Engine/Script/SoundApi.cpp
  Engine/Script/ExtBindings.cpp
  Engine/Script/Resources.cpp
  Engine/Script/MaterialParse.cpp
  Engine/Script/ShaderParse.cpp
  Engine/Script/AtmosphereParse.cpp
  Engine/Script/RenderSettings.cpp
  Engine/Script/PipelineParse.cpp
  Engine/Script/PipelineDts.cpp
  Engine/Script/ResourceMeshes.cpp
  Engine/Script/ResourceBuffers.cpp
  Engine/Script/RenderTexture.cpp
  Engine/Script/Content.cpp
  Engine/Script/ModelApi.cpp
  Engine/Script/NativeColumns.cpp
  Engine/Script/OperatorParams.cpp
  Engine/Script/Library.cpp
  Engine/Script/LibraryDts.cpp
  Engine/Script/CanvasApi.cpp
  Engine/Script/GeometryApi.cpp
  Engine/Script/Schema.cpp
  Engine/Script/ContextDts.cpp
  Engine/Script/Host.cpp)
target_include_directories(haniya_script PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/Engine/Script/include" PRIVATE "${PROJECT_BINARY_DIR}/generated")
target_link_libraries(haniya_script PUBLIC haniya_world haniya_render haniya_content)
target_link_libraries(haniya_script PRIVATE haniya_quickjs nlohmann_json::nlohmann_json)
if(MSVC)
  target_compile_options(haniya_script PRIVATE /W4 /permissive- /utf-8)
else()
  target_compile_options(haniya_script PRIVATE -Wall -Wextra -Wpedantic)
endif()

if(BUILD_TESTING)
  add_executable(ScriptTests Tests/Contracts/ScriptTests.cpp Tests/Contracts/ScriptEdgeTests.cpp Tests/Contracts/ScriptM2Tests.cpp Tests/Contracts/ScriptM2CTests.cpp)
  target_link_libraries(ScriptTests PRIVATE haniya_script nlohmann_json::nlohmann_json)
  add_test(NAME ScriptHost COMMAND ScriptTests)
  add_executable(ScriptEventTests Tests/Contracts/ScriptEventTests.cpp)
  target_link_libraries(ScriptEventTests PRIVATE haniya_script)
  add_test(NAME ScriptEvents COMMAND ScriptEventTests)
  add_executable(DevelopTests Tests/Contracts/DevelopTests.cpp)
  target_link_libraries(DevelopTests PRIVATE haniya_script)
  add_test(NAME Develop COMMAND DevelopTests)
  add_executable(ScriptLimitsTests Tests/Contracts/ScriptLimitsTests.cpp)
  target_link_libraries(ScriptLimitsTests PRIVATE haniya_script)
  add_test(NAME ScriptLimits COMMAND ScriptLimitsTests)
  add_executable(ScriptQueryTests Tests/Contracts/ScriptQueryTests.cpp)
  target_link_libraries(ScriptQueryTests PRIVATE haniya_script)
  add_test(NAME ScriptQuery COMMAND ScriptQueryTests)
  add_executable(ScriptLibraryTests Tests/Contracts/ScriptLibraryTests.cpp)
  target_link_libraries(ScriptLibraryTests PRIVATE haniya_script)
  add_test(NAME ScriptLibrary COMMAND ScriptLibraryTests)
  add_test(NAME ScriptTypecheck COMMAND Python3::Interpreter
    "${PROJECT_SOURCE_DIR}/Tests/ScriptTypecheck.py"
    $<TARGET_FILE:ScriptTests> $<TARGET_FILE:RuntimeTests> $<TARGET_FILE:SampleExtension>
    "${PROJECT_BINARY_DIR}" "$<CONFIG>")
  set_tests_properties(ScriptTypecheck PROPERTIES SKIP_RETURN_CODE 77)
endif()
