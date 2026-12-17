# M1-A JS runtime trial (Docs/Decisions/D-007-JsRuntime.md). Off by default.
option(HANIYA_JS_TRIAL "Build the QuickJS-ng runtime trial harness" OFF)
if(NOT HANIYA_JS_TRIAL)
  return()
endif()

add_executable(JsTrialBaseline Tests/Trials/JsTrial.cpp)
target_compile_definitions(JsTrialBaseline PRIVATE TRIAL_BASELINE)
target_compile_features(JsTrialBaseline PRIVATE cxx_std_20)

add_executable(JsTrialQuickJs Tests/Trials/JsTrial.cpp)
target_link_libraries(JsTrialQuickJs PRIVATE haniya_quickjs)
target_compile_features(JsTrialQuickJs PRIVATE cxx_std_20)
