# G04: one workload and trace format, independently selectable drawing backends.
if(NOT HANIYA_RENDER_VULKAN AND NOT HANIYA_RENDER_OPENGL)
  return()
endif()

set(trial_sources Tests/Trials/RenderTrial.cpp Tests/Trials/TrialAllocations.cpp Tests/Trials/Tour.cpp)
add_executable(RenderTrial EXCLUDE_FROM_ALL ${trial_sources})
target_link_libraries(RenderTrial PRIVATE haniya_text haniya_decode nlohmann_json::nlohmann_json)
target_compile_definitions(RenderTrial PRIVATE
  "HANIYA_FONT_SANS=\"${HANIYA_FONT_SANS}\""
  "HANIYA_SAMPLES=\"${PROJECT_SOURCE_DIR}/Samples\"")

if(HANIYA_RENDER_VULKAN)
  target_sources(RenderTrial PRIVATE Tests/Trials/RenderTrialVulkan.cpp)
  target_compile_definitions(RenderTrial PRIVATE HANIYA_TRIAL_VULKAN)
  target_link_libraries(RenderTrial PRIVATE haniya_material_compiler)
  haniya_slang_runtime(RenderTrial)

  # Explicit demo target. The developer saves the edited window material before
  # baking. Keep the normal game component and its shader manifest untouched.
  set(tour_dir "${CMAKE_CURRENT_BINARY_DIR}/tour/$<CONFIG>")
  set(tour_shader "${tour_dir}/project/window.slang")
  set(tour_data "${tour_dir}/BakedShaders.inc")
  add_custom_command(OUTPUT "${tour_data}"
    COMMAND BakeShaders "${tour_data}.tmp" "${tour_shader}"
    COMMAND "${CMAKE_COMMAND}" -E rename "${tour_data}.tmp" "${tour_data}"
    DEPENDS BakeShaders "${tour_shader}" VERBATIM)
  add_executable(RenderReplay EXCLUDE_FROM_ALL ${trial_sources} Tests/Trials/RenderTrialVulkan.cpp
    Engine/Renderer/Baked.cpp "${tour_data}")
  target_include_directories(RenderReplay PRIVATE "${tour_dir}")
  target_compile_definitions(RenderReplay PRIVATE HANIYA_TRIAL_VULKAN HANIYA_TOUR_REPLAY
    "HANIYA_FONT_SANS=\"fonts/NotoSans-Regular.ttf\"" "HANIYA_SAMPLES=\".\"")
  target_link_libraries(RenderReplay PRIVATE haniya_renderer haniya_text haniya_decode nlohmann_json::nlohmann_json)
endif()

if(HANIYA_RENDER_OPENGL)
  target_sources(RenderTrial PRIVATE Tests/Trials/RenderTrialOpenGL.cpp)
  target_compile_definitions(RenderTrial PRIVATE HANIYA_TRIAL_OPENGL)
  target_link_libraries(RenderTrial PRIVATE haniya_graphics haniya_framerender raylib)
endif()
