# M3-A: the build graph, its cache on disk and the nodes a project gives it. Development only: players never link it.
find_package(Threads REQUIRED)
include(cmake/SourceDigest.cmake)
include(cmake/ScriptTools.cmake)
include(cmake/Zip.cmake)
# Reads the statements of transpiled modules (ThirdParty.md).
FetchContent_Declare(acorn
  URL https://registry.npmjs.org/acorn/-/acorn-8.15.0.tgz
  URL_HASH SHA256=e46eae89bd9761f16d1d25563b837b55b4b78f3ece06ee0b9789cb2644f523b3
  SOURCE_SUBDIR unused)
FetchContent_MakeAvailable(acorn)
if(HANIYA_BUILD_TOOLS)
  install(FILES "${acorn_SOURCE_DIR}/LICENSE" DESTINATION licenses RENAME acorn.txt COMPONENT Tools)
endif()
set(cook_js "${CMAKE_CURRENT_SOURCE_DIR}/Engine/Cook/Js")
haniya_embed("${PROJECT_BINARY_DIR}/generated/CookScripts.inc" cookScripts
  acorn.js "${acorn_SOURCE_DIR}/dist/acorn.js" Facts.js "${cook_js}/Facts.js" Capture.js "${cook_js}/Capture.js"
  Look.js "${cook_js}/Look.js" Restore.js "${cook_js}/Restore.js" Calls.js "${cook_js}/Calls.js" Function.js "${cook_js}/Function.js")
set(cook_digest "${PROJECT_BINARY_DIR}/generated/EngineDigest.inc")
set(digested)
foreach(module Base World Render Assets Content Import Formats Script Extensions Cook)
  list(APPEND digested "${CMAKE_CURRENT_SOURCE_DIR}/Engine/${module}/*")
endforeach()
haniya_source_digest("${cook_digest}" engineDigest ${digested} "${CMAKE_CURRENT_SOURCE_DIR}/cmake/*.cmake")

add_library(haniya_cook STATIC
  Engine/Cook/Files.cpp
  Engine/Cook/Process.cpp
  Engine/Cook/Compilers.cpp
  Engine/Cook/TypeScript.cpp
  Engine/Cook/Packages.cpp
  Engine/Cook/Zip.cpp
  Engine/Cook/Package.cpp
  Engine/Cook/PackageCheck.cpp
  Engine/Cook/Store.cpp
  Engine/Cook/Builder.cpp
  Engine/Cook/Modules.cpp
  Engine/Cook/Script.cpp
  Engine/Cook/Contents.cpp
  Engine/Cook/Watcher.cpp
  Engine/Cook/Strip.cpp
  Engine/Cook/Rewriter.cpp
  Engine/Cook/NativeScripts.cpp
  Engine/Cook/Release.cpp
  Engine/Cook/ReleasePackages.cpp
  Engine/Cook/Decoders.cpp
  Engine/Cook/Standing.cpp
  Engine/Cook/Project.cpp
  Engine/Cook/Shaders.cpp
  Engine/Cook/Report.cpp
  Engine/Cook/Reuse.cpp Engine/Cook/Remembered.cpp)
target_sources(haniya_cook PRIVATE "${PROJECT_BINARY_DIR}/generated/EngineDigest.inc")
target_include_directories(haniya_cook PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/Engine/Cook/include" PRIVATE "${PROJECT_BINARY_DIR}/generated")
target_link_libraries(haniya_cook PUBLIC haniya_runtime PRIVATE haniya_script_native haniya_zip nlohmann_json::nlohmann_json Threads::Threads)
if(MSVC)
  target_compile_options(haniya_cook PRIVATE /W4 /permissive- /utf-8)
else()
  target_compile_options(haniya_cook PRIVATE -Wall -Wextra -Wpedantic)
endif()

if(BUILD_TESTING)
  foreach(test Cook CookProject Release Compiled Reuse OnDemand Package)
    add_executable(${test}Tests Tests/Contracts/${test}Tests.cpp)
    target_link_libraries(${test}Tests PRIVATE haniya_cook nlohmann_json::nlohmann_json)
    if(MSVC)
      target_compile_options(${test}Tests PRIVATE /W4 /permissive- /utf-8)
    endif()
    add_test(NAME ${test} COMMAND ${test}Tests)
  endforeach()
  target_link_libraries(CompiledTests PRIVATE haniya_script_native)
  # With the programs that check and translate TypeScript, and an extension that adds to its declarations.
  add_executable(TypeScriptTests Tests/Contracts/TypeScriptTests.cpp)
  target_link_libraries(TypeScriptTests PRIVATE haniya_cook)
  add_dependencies(TypeScriptTests haniya_script_tools)
  add_test(NAME TypeScript COMMAND TypeScriptTests "${HANIYA_SCRIPT_TOOLS}" $<TARGET_FILE:SampleExtension> "${PROJECT_SOURCE_DIR}/Samples")
endif()
