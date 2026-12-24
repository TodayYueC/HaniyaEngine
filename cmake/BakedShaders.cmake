# Included after haniya_slang_runtime in Vulkan.cmake. Only development clients and the
# build-time baker link the compiler; the generated data is the sole bridge to the player.
add_library(haniya_material_compiler STATIC Engine/Renderer/MaterialCompiler.cpp Engine/Renderer/PassCompiler.cpp Engine/Renderer/RawShaderCheck.cpp Engine/Renderer/ShaderUses.cpp Engine/Renderer/BakeShaders.cpp Engine/Renderer/ShaderBindings.cpp Engine/Renderer/ShaderReference.cpp)
target_link_libraries(haniya_material_compiler PUBLIC haniya_renderer haniya_shaders)

add_executable(BakeShaders Tools/BakeShaders.cpp)
target_include_directories(BakeShaders PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/Engine/Renderer")
target_link_libraries(BakeShaders PRIVATE haniya_material_compiler)
set_target_properties(BakeShaders PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/shader-tools")
haniya_slang_runtime(BakeShaders)

set(baked_dir "${CMAKE_CURRENT_BINARY_DIR}/generated/shaders/$<CONFIG>")
set(baked_data "${baked_dir}/BakedShaders.inc")
add_custom_command(OUTPUT "${baked_data}"
  COMMAND "${CMAKE_COMMAND}" -E make_directory "${baked_dir}"
  COMMAND BakeShaders "${baked_data}.tmp"
  COMMAND "${CMAKE_COMMAND}" -E rename "${baked_data}.tmp" "${baked_data}"
  DEPENDS BakeShaders Engine/Renderer/Shaders.hpp Engine/Renderer/ShaderLighting.hpp Engine/Renderer/ShaderLayers.hpp Engine/Renderer/ShaderLayout.hpp Engine/Renderer/ShaderCommon.hpp Engine/Renderer/ShaderHooks.hpp Engine/Renderer/ShaderHookEntries.hpp Engine/Renderer/IblShaders.hpp Engine/Renderer/AtmosphereShaders.hpp Engine/Renderer/SmoothingShaders.hpp Engine/Renderer/ShaderMotion.hpp Engine/Renderer/PassCompiler.hpp Engine/Renderer/Materials.hpp
  COMMENT "Baking built-in SPIR-V for the player" VERBATIM)
add_custom_target(haniya_bake_shaders DEPENDS "${baked_data}")

add_library(haniya_baked_materials STATIC Engine/Renderer/Baked.cpp)
add_dependencies(haniya_baked_materials haniya_bake_shaders)
target_include_directories(haniya_baked_materials PRIVATE "${baked_dir}")
target_link_libraries(haniya_baked_materials PUBLIC haniya_renderer)

if(BUILD_TESTING)
  add_executable(BakedMaterialsTests Tests/Contracts/BakedMaterialsTests.cpp)
  target_link_libraries(BakedMaterialsTests PRIVATE haniya_baked_materials)
  add_test(NAME BakedVariants COMMAND BakedMaterialsTests --variants)
  # Vulkan.cmake sets the shared validation arguments and environment after this include.
  function(haniya_register_baked_draw)
    add_test(NAME BakedDraw COMMAND BakedMaterialsTests ${validation_args})
    set_tests_properties(BakedDraw PROPERTIES SKIP_RETURN_CODE 77 ENVIRONMENT "${validation_env}" RUN_SERIAL TRUE)
  endfunction()
  cmake_language(DEFER CALL haniya_register_baked_draw)
endif()
