# M1-A JS runtime trial (Docs/Decisions/D-007-JsRuntime.md). Off by default; fetches QuickJS-ng.
option(HANIYA_JS_TRIAL "Build the QuickJS-ng runtime trial harness" OFF)
if(NOT HANIYA_JS_TRIAL)
  return()
endif()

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
add_library(haniya_quickjs_trial STATIC ${qjs_core_sources})
set_target_properties(haniya_quickjs_trial PROPERTIES
  C_STANDARD 11
  C_STANDARD_REQUIRED ON
  C_EXTENSIONS ON)
target_include_directories(haniya_quickjs_trial PUBLIC "${quickjs_SOURCE_DIR}")
target_compile_definitions(haniya_quickjs_trial PRIVATE QUICKJS_NG_BUILD _GNU_SOURCE)
if(WIN32)
  target_compile_definitions(haniya_quickjs_trial PRIVATE WIN32_LEAN_AND_MEAN _WIN32_WINNT=0x0601)
endif()
if(MSVC)
  target_compile_options(haniya_quickjs_trial PRIVATE /W0)
  check_c_compiler_flag(/experimental:c11atomics HANIYA_MSVC_C11_ATOMICS)
  if(HANIYA_MSVC_C11_ATOMICS)
    target_compile_options(haniya_quickjs_trial PRIVATE /experimental:c11atomics)
  endif()
else()
  target_compile_options(haniya_quickjs_trial PRIVATE -w -funsigned-char)
  find_package(Threads REQUIRED)
  target_link_libraries(haniya_quickjs_trial PRIVATE m Threads::Threads)
endif()

add_executable(JsTrialBaseline Tests/Trials/JsTrial.cpp)
target_compile_definitions(JsTrialBaseline PRIVATE TRIAL_BASELINE)
target_compile_features(JsTrialBaseline PRIVATE cxx_std_20)

add_executable(JsTrialQuickJs Tests/Trials/JsTrial.cpp)
target_link_libraries(JsTrialQuickJs PRIVATE haniya_quickjs_trial)
target_compile_features(JsTrialQuickJs PRIVATE cxx_std_20)
