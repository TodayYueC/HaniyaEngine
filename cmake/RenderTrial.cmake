# G04: one workload and trace format, independently selectable drawing backends.
if(NOT HANIYA_RENDER_VULKAN AND NOT HANIYA_RENDER_OPENGL)
  return()
endif()

add_executable(RenderTrial EXCLUDE_FROM_ALL Tests/Trials/RenderTrial.cpp Tests/Trials/TrialAllocations.cpp)
target_link_libraries(RenderTrial PRIVATE haniya_text haniya_decode nlohmann_json::nlohmann_json)
target_compile_definitions(RenderTrial PRIVATE
  "HANIYA_FONT_SANS=\"${HANIYA_FONT_SANS}\""
  "HANIYA_SAMPLES=\"${PROJECT_SOURCE_DIR}/Samples\"")

if(HANIYA_RENDER_VULKAN)
  target_sources(RenderTrial PRIVATE Tests/Trials/RenderTrialVulkan.cpp)
  target_compile_definitions(RenderTrial PRIVATE HANIYA_TRIAL_VULKAN)
  target_link_libraries(RenderTrial PRIVATE haniya_material_compiler)
  haniya_slang_runtime(RenderTrial)
endif()

if(HANIYA_RENDER_OPENGL)
  target_sources(RenderTrial PRIVATE Tests/Trials/RenderTrialOpenGL.cpp)
  target_compile_definitions(RenderTrial PRIVATE HANIYA_TRIAL_OPENGL)
  target_link_libraries(RenderTrial PRIVATE haniya_graphics haniya_framerender raylib)
endif()
