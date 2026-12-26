# Vulkan renderer foundation (D-003, G01): SDL3 platform layer, volk, VMA, Vulkan-Headers and the
# Slang shader compiler, all at pinned versions. Nothing here needs an installed Vulkan SDK.
FetchContent_Declare(vulkan_headers
  URL https://codeload.github.com/KhronosGroup/Vulkan-Headers/tar.gz/refs/tags/vulkan-sdk-1.4.370.0
  URL_HASH SHA256=e5c30210ffe513138552c12f5e3cc98224c9982df6ed93a4b7c76e7a8524ac1e)
# volk and VMA are compiled into haniya_gpu directly; their own CMake projects are not used.
FetchContent_Declare(volk
  URL https://codeload.github.com/zeux/volk/tar.gz/refs/tags/vulkan-sdk-1.4.370.0
  URL_HASH SHA256=95a1baa6c87a59da748f16a8aa96e44e6b2a5ae37d5e4969d6a00f39a0024292
  SOURCE_SUBDIR unused)
FetchContent_Declare(vma
  URL https://codeload.github.com/GPUOpen-LibrariesAndSDKs/VulkanMemoryAllocator/tar.gz/refs/tags/v3.5.0
  URL_HASH SHA256=c5f3db848fca9cb9726b41f256cc3007773321fa92a86d1e0902e66474e8a9e3
  SOURCE_SUBDIR unused)
if(WIN32)
  FetchContent_Declare(slang
    URL https://github.com/shader-slang/slang/releases/download/v2026.24.1/slang-2026.24.1-windows-x86_64.zip
    URL_HASH SHA256=ce59e80bc83f2d7356e77ee5bb91ba28fa22efed293c1215e1cf3ed99c2a4cd2
    SOURCE_SUBDIR unused)
else()
  FetchContent_Declare(slang
    URL https://github.com/shader-slang/slang/releases/download/v2026.24.1/slang-2026.24.1-linux-x86_64.tar.gz
    URL_HASH SHA256=1363fee47ee95a0b6041504fea1d8a89d83d96f546a38a53fe4584bd77a912c9
    SOURCE_SUBDIR unused)
endif()
FetchContent_MakeAvailable(vulkan_headers volk vma slang)

add_library(haniya_gpu STATIC Engine/Gpu/Instance.cpp Engine/Gpu/Formats.cpp Engine/Gpu/Device.cpp Engine/Gpu/Resources.cpp Engine/Gpu/Pipelines.cpp Engine/Gpu/StorageViews.cpp
  Engine/Gpu/Commands.cpp Engine/Gpu/Submit.cpp Engine/Gpu/Transfer.cpp Engine/Gpu/Fill.cpp Engine/Gpu/Statistics.cpp Engine/Gpu/Swapchain.cpp Engine/Gpu/Needs.cpp Engine/Gpu/Native.cpp
  Engine/Gpu/Vma.cpp "${volk_SOURCE_DIR}/volk.c")
target_include_directories(haniya_gpu PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/Engine/Gpu/include")
target_include_directories(haniya_gpu SYSTEM PRIVATE "${volk_SOURCE_DIR}" "${vma_SOURCE_DIR}/include")
target_compile_definitions(haniya_gpu PRIVATE VK_NO_PROTOTYPES VMA_STATIC_VULKAN_FUNCTIONS=0 VMA_DYNAMIC_VULKAN_FUNCTIONS=1)
target_link_libraries(haniya_gpu PUBLIC haniya_base haniya_platform PRIVATE Vulkan::Headers SDL3::SDL3-static ${CMAKE_DL_LIBS})
if(MSVC)
  set_source_files_properties(Engine/Gpu/Vma.cpp "${volk_SOURCE_DIR}/volk.c" PROPERTIES COMPILE_OPTIONS "/W0")
else()
  set_source_files_properties(Engine/Gpu/Vma.cpp "${volk_SOURCE_DIR}/volk.c" PROPERTIES COMPILE_OPTIONS "-w")
endif()

add_library(haniya_slang SHARED IMPORTED)
if(WIN32)
  set_target_properties(haniya_slang PROPERTIES
    IMPORTED_LOCATION "${slang_SOURCE_DIR}/bin/slang-compiler.dll"
    IMPORTED_IMPLIB "${slang_SOURCE_DIR}/lib/slang-compiler.lib")
  set(HANIYA_SLANG_RUNTIME "${slang_SOURCE_DIR}/bin/slang-compiler.dll" "${slang_SOURCE_DIR}/bin/slang-glslang.dll"
    "${slang_SOURCE_DIR}/bin/slang-glsl-module.dll")
else()
  set_target_properties(haniya_slang PROPERTIES IMPORTED_LOCATION "${slang_SOURCE_DIR}/lib/libslang-compiler.so")
  set(HANIYA_SLANG_RUNTIME)
endif()
set_target_properties(haniya_slang PROPERTIES INTERFACE_INCLUDE_DIRECTORIES "${slang_SOURCE_DIR}/include")
add_library(haniya_shaders STATIC Engine/Gpu/Shaders.cpp Engine/Gpu/ShaderBytes.cpp)
target_include_directories(haniya_shaders PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/Engine/Gpu/include")
target_link_libraries(haniya_shaders PUBLIC haniya_base PRIVATE haniya_slang)
install(FILES "${slang_SOURCE_DIR}/LICENSE" DESTINATION licenses RENAME slang.txt COMPONENT Editor OPTIONAL)

# G03: draws render frames with haniya_gpu; replaces the raylib FrameRenderer.
add_library(haniya_renderer STATIC Engine/Renderer/Renderer.cpp Engine/Renderer/PipelineStore.cpp Engine/Renderer/Rehearsal.cpp Engine/Renderer/Materials.cpp Engine/Renderer/ShaderLibrary.cpp
  Engine/Renderer/FrameRecorder.cpp Engine/Renderer/SceneUpload.cpp Engine/Renderer/ViewPlan.cpp Engine/Renderer/ShadowPlan.cpp Engine/Renderer/LampShadows.cpp
  Engine/Renderer/FrameUpload.cpp Engine/Renderer/SceneDraw.cpp
  Engine/Renderer/ViewMath.cpp Engine/Renderer/DeviceUpload.cpp
  Engine/Renderer/TextureUpload.cpp Engine/Renderer/TextureFormats.cpp Engine/Renderer/MaterialPipelines.cpp Engine/Renderer/Graph.cpp
  Engine/Renderer/PassGraph.cpp Engine/Renderer/Ibl.cpp Engine/Renderer/Atmosphere.cpp
  Engine/Renderer/PassBinding.cpp Engine/Renderer/CustomPasses.cpp
  Engine/Renderer/PipelineGraph.cpp Engine/Renderer/Smoothing.cpp Engine/Renderer/SceneSamples.cpp Engine/Renderer/Reads.cpp Engine/Renderer/NativePasses.cpp Engine/Renderer/Motion.cpp Engine/Renderer/Bend.cpp)
target_include_directories(haniya_renderer PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/Engine/Renderer/include")
target_link_libraries(haniya_renderer PUBLIC haniya_render haniya_gpu)

# Copies the Slang runtime next to an executable that links haniya_shaders.
function(haniya_slang_runtime target)
  foreach(dll ${HANIYA_SLANG_RUNTIME})
    add_custom_command(TARGET ${target} POST_BUILD COMMAND ${CMAKE_COMMAND} -E copy_if_different "${dll}" "$<TARGET_FILE_DIR:${target}>")
  endforeach()
endfunction()
include(cmake/BakedShaders.cmake)

# Validation: point at a directory holding VkLayer_khronos_validation.json. Tests then require
# zero validation messages; without it they run unvalidated and say so.
set(HANIYA_VULKAN_LAYER_PATH "" CACHE PATH "Directory with the Khronos validation layer manifest")
# Fail instead of running unvalidated when the layer cannot be loaded.
option(HANIYA_VULKAN_REQUIRE_VALIDATION "GPU tests fail unless the validation layer is active" OFF)
# A Vulkan loader for the tests only. The system loader ignores VK_ADD_LAYER_PATH and
# VK_DRIVER_FILES in elevated processes; a loader built with LOADER_USE_UNSAFE_FILE_SEARCH=ON
# honours them, so validation and the no-driver case run there too (see Docs/Contracts/Gpu.md).
set(HANIYA_VULKAN_LOADER "" CACHE FILEPATH "Vulkan loader library used by the GPU tests")

option(HANIYA_PROFILE "Build Tracy zones into development builds" OFF)
if(HANIYA_PROFILE)
  FetchContent_Declare(tracy
    URL https://codeload.github.com/wolfpld/tracy/tar.gz/refs/tags/v0.15.0
    URL_HASH SHA256=3d57da54aa67d7875da1e8fecd0bd5957675cef73c27dd52bffb6ab8d290a5e6)
  set(TRACY_ENABLE ON CACHE BOOL "" FORCE)
  set(TRACY_ON_DEMAND ON CACHE BOOL "" FORCE)
  FetchContent_MakeAvailable(tracy)
  target_link_libraries(haniya_gpu PUBLIC Tracy::TracyClient)
  target_compile_definitions(haniya_gpu PUBLIC HANIYA_PROFILE=1)
  install(FILES "${tracy_SOURCE_DIR}/LICENSE" DESTINATION licenses RENAME tracy.txt COMPONENT Editor)
endif()

foreach(leaf haniya_gpu haniya_shaders haniya_renderer)
  if(MSVC)
    target_compile_options(${leaf} PRIVATE /W4 /permissive- /utf-8)
  else()
    target_compile_options(${leaf} PRIVATE -Wall -Wextra -Wpedantic)
  endif()
endforeach()
if(NOT MSVC)
  # Vulkan structures are initialised as {sType} with the rest zeroed, by design.
  target_compile_options(haniya_gpu PRIVATE -Wno-missing-field-initializers)
endif()

if(BUILD_TESTING)
  # Offscreen drawing on every usable adapter; skipped (77) on machines without a Vulkan 1.3 GPU.
  add_executable(GpuTests Tests/Contracts/GpuTests.cpp)
  target_link_libraries(GpuTests PRIVATE haniya_gpu haniya_shaders)
  haniya_slang_runtime(GpuTests)
  set(validation_args)
  set(validation_env)
  set(loader_env)
  if(HANIYA_VULKAN_LOADER)
    set(loader_env "HANIYA_VULKAN_LOADER=${HANIYA_VULKAN_LOADER}")
  endif()
  if(HANIYA_VULKAN_LAYER_PATH)
    # Synchronisation validation checks the barriers between lists and queues as well.
    set(validation_env "VK_ADD_LAYER_PATH=${HANIYA_VULKAN_LAYER_PATH}" "VK_KHRONOS_VALIDATION_VALIDATE_SYNC=1")
  endif()
  list(APPEND validation_env ${loader_env})
  if(HANIYA_VULKAN_REQUIRE_VALIDATION)
    set(validation_args --require-validation)
  endif()
  add_test(NAME Gpu COMMAND GpuTests ${validation_args})
  set_tests_properties(Gpu PROPERTIES SKIP_RETURN_CODE 77 ENVIRONMENT "${validation_env}")
  # The loader sees no driver at all: the error must be readable and nothing may crash.
  add_test(NAME GpuUnavailable COMMAND GpuTests --expect-unavailable)
  set_tests_properties(GpuUnavailable PROPERTIES ENVIRONMENT
    "VK_DRIVER_FILES=${CMAKE_CURRENT_BINARY_DIR}/no-such-driver.json;VK_ICD_FILENAMES=${CMAKE_CURRENT_BINARY_DIR}/no-such-driver.json;${loader_env}")
  # G02: timelines, queues, uploads, deferred release, bindless resources, compute, caches.
  add_executable(RhiTests Tests/Contracts/RhiTests.cpp)
  target_link_libraries(RhiTests PRIVATE haniya_gpu haniya_shaders)
  haniya_slang_runtime(RhiTests)
  add_test(NAME Rhi COMMAND RhiTests ${validation_args})
  set_tests_properties(Rhi PROPERTIES SKIP_RETURN_CODE 77 ENVIRONMENT "${validation_env}" RUN_SERIAL TRUE)
  # G03: the renderer for render frames, with the R08 FrameRender cases on the new backend.
  add_executable(RendererTests Tests/Contracts/RendererTests.cpp)
  target_link_libraries(RendererTests PRIVATE haniya_material_compiler haniya_text)
  target_compile_definitions(RendererTests PRIVATE "HANIYA_FONT_SANS=\"${HANIYA_FONT_SANS}\"" "HANIYA_FONT_SANS_SC=\"${HANIYA_FONT_SANS_SC}\"")
  haniya_slang_runtime(RendererTests)
  add_test(NAME Renderer COMMAND RendererTests ${validation_args})
  set_tests_properties(Renderer PROPERTIES SKIP_RETURN_CODE 77 ENVIRONMENT "${validation_env}" RUN_SERIAL TRUE)
  # The Stage 3 demo games (Street, Transit) drawn offscreen by the new renderer.
  add_executable(Stage3DemoVulkanTests Tests/Stage3DemoTests.cpp)
  target_link_libraries(Stage3DemoVulkanTests PRIVATE haniya_gameapi haniya_material_compiler)
  target_compile_definitions(Stage3DemoVulkanTests PRIVATE HANIYA_DEMO_VULKAN=1)
  haniya_slang_runtime(Stage3DemoVulkanTests)
  add_test(NAME Stage3DemoVulkan COMMAND Stage3DemoVulkanTests "${PROJECT_SOURCE_DIR}/Samples" --graphics)
  set_tests_properties(Stage3DemoVulkan PROPERTIES SKIP_RETURN_CODE 77 ENVIRONMENT "${validation_env}" RUN_SERIAL TRUE)
  add_executable(OptimizeTests Tests/Contracts/OptimizeTests.cpp)
  target_link_libraries(OptimizeTests PRIVATE haniya_material_compiler haniya_content)
  haniya_slang_runtime(OptimizeTests)
  add_test(NAME Optimize COMMAND OptimizeTests ${validation_args})
  set_tests_properties(Optimize PROPERTIES SKIP_RETURN_CODE 77 ENVIRONMENT "${validation_env}" RUN_SERIAL TRUE)
  add_executable(ShaderLibraryTests Tests/Contracts/ShaderLibraryTests.cpp)
  target_link_libraries(ShaderLibraryTests PRIVATE haniya_material_compiler haniya_baked_materials)
  haniya_slang_runtime(ShaderLibraryTests)
  add_test(NAME ShaderLibrary COMMAND ShaderLibraryTests)
  add_executable(InFlightTests Tests/Contracts/InFlightTests.cpp)
  target_link_libraries(InFlightTests PRIVATE haniya_material_compiler)
  haniya_slang_runtime(InFlightTests)
  add_test(NAME InFlight COMMAND InFlightTests ${validation_args})
  set_tests_properties(InFlight PROPERTIES SKIP_RETURN_CODE 77 ENVIRONMENT "${validation_env}" RUN_SERIAL TRUE)
  add_executable(OpenRendererTests Tests/Contracts/OpenRendererTests.cpp Tests/Contracts/MaterialFeatureTests.cpp)
  target_link_libraries(OpenRendererTests PRIVATE haniya_material_compiler)
  haniya_slang_runtime(OpenRendererTests)
  add_test(NAME OpenRenderer COMMAND OpenRendererTests ${validation_args})
  set_tests_properties(OpenRenderer PROPERTIES SKIP_RETURN_CODE 77 ENVIRONMENT "${validation_env}" RUN_SERIAL TRUE)
  add_executable(DualLayerShaderTests Tests/Contracts/DualLayerShaderTests.cpp Tests/Contracts/MaterialContractTests.cpp Tests/Contracts/ShaderDataTests.cpp)
  target_link_libraries(DualLayerShaderTests PRIVATE haniya_material_compiler)
  haniya_slang_runtime(DualLayerShaderTests)
  add_test(NAME DualLayerShader COMMAND DualLayerShaderTests ${validation_args})
  set_tests_properties(DualLayerShader PROPERTIES SKIP_RETURN_CODE 77 ENVIRONMENT "${validation_env}" RUN_SERIAL TRUE)
  add_executable(OpenShadingTests Tests/Contracts/OpenShadingTests.cpp)
  target_link_libraries(OpenShadingTests PRIVATE haniya_material_compiler)
  haniya_slang_runtime(OpenShadingTests)
  add_test(NAME OpenShading COMMAND OpenShadingTests ${validation_args})
  set_tests_properties(OpenShading PROPERTIES SKIP_RETURN_CODE 77 ENVIRONMENT "${validation_env}" RUN_SERIAL TRUE)
  add_executable(ShaderTextureTests Tests/Contracts/ShaderTextureTests.cpp)
  target_link_libraries(ShaderTextureTests PRIVATE haniya_material_compiler)
  haniya_slang_runtime(ShaderTextureTests)
  add_test(NAME ShaderTexture COMMAND ShaderTextureTests ${validation_args})
  set_tests_properties(ShaderTexture PROPERTIES SKIP_RETURN_CODE 77 ENVIRONMENT "${validation_env}" RUN_SERIAL TRUE)
  add_executable(DrawStateTests Tests/Contracts/DrawStateTests.cpp)
  target_link_libraries(DrawStateTests PRIVATE haniya_material_compiler)
  haniya_slang_runtime(DrawStateTests)
  add_test(NAME DrawState COMMAND DrawStateTests ${validation_args})
  set_tests_properties(DrawState PROPERTIES SKIP_RETURN_CODE 77 ENVIRONMENT "${validation_env}" RUN_SERIAL TRUE)
  add_executable(SceneShaderTests Tests/Contracts/SceneShaderTests.cpp Tests/Contracts/BeforeSceneTests.cpp)
  target_link_libraries(SceneShaderTests PRIVATE haniya_material_compiler)
  haniya_slang_runtime(SceneShaderTests)
  add_test(NAME SceneShader COMMAND SceneShaderTests ${validation_args})
  set_tests_properties(SceneShader PROPERTIES SKIP_RETURN_CODE 77 ENVIRONMENT "${validation_env}" RUN_SERIAL TRUE)
  add_executable(LensLightTests Tests/Contracts/LensLightTests.cpp)
  target_link_libraries(LensLightTests PRIVATE haniya_material_compiler)
  haniya_slang_runtime(LensLightTests)
  add_test(NAME LensLight COMMAND LensLightTests ${validation_args})
  set_tests_properties(LensLight PROPERTIES SKIP_RETURN_CODE 77 ENVIRONMENT "${validation_env}" RUN_SERIAL TRUE)
  add_executable(ShadowTests Tests/Contracts/ShadowTests.cpp)
  target_link_libraries(ShadowTests PRIVATE haniya_material_compiler)
  haniya_slang_runtime(ShadowTests)
  add_test(NAME Shadows COMMAND ShadowTests ${validation_args})
  set_tests_properties(Shadows PROPERTIES SKIP_RETURN_CODE 77 ENVIRONMENT "${validation_env}" RUN_SERIAL TRUE)
  add_executable(RenderGraphTests Tests/Contracts/RenderGraphTests.cpp Tests/Contracts/CustomPassTests.cpp Tests/Contracts/PassCompositionTests.cpp Tests/Contracts/RenderPlanTests.cpp
    Tests/Contracts/PassContractTests.cpp Tests/Contracts/TargetColourTests.cpp)
  target_link_libraries(RenderGraphTests PRIVATE haniya_material_compiler)
  haniya_slang_runtime(RenderGraphTests)
  add_test(NAME RenderGraph COMMAND RenderGraphTests ${validation_args})
  set_tests_properties(RenderGraph PROPERTIES SKIP_RETURN_CODE 77 ENVIRONMENT "${validation_env}" RUN_SERIAL TRUE)
  add_executable(AtmosphereTests Tests/Contracts/AtmosphereTests.cpp Tests/Contracts/AtmosphereIblLutTests.cpp Tests/Contracts/IblTests.cpp
    Tests/Contracts/FilterTests.cpp)
  target_link_libraries(AtmosphereTests PRIVATE haniya_material_compiler)
  haniya_slang_runtime(AtmosphereTests)
  add_test(NAME Atmosphere COMMAND AtmosphereTests ${validation_args})
  set_tests_properties(Atmosphere PROPERTIES SKIP_RETURN_CODE 77 ENVIRONMENT "${validation_env}" RUN_SERIAL TRUE)
  add_executable(PassSmoothTests Tests/Contracts/PassSmoothTests.cpp)
  target_link_libraries(PassSmoothTests PRIVATE haniya_material_compiler)
  haniya_slang_runtime(PassSmoothTests)
  add_test(NAME PassSmooth COMMAND PassSmoothTests ${validation_args})
  set_tests_properties(PassSmooth PROPERTIES SKIP_RETURN_CODE 77 ENVIRONMENT "${validation_env}" RUN_SERIAL TRUE)
  add_executable(SmoothingTests Tests/Contracts/SmoothingTests.cpp)
  target_link_libraries(SmoothingTests PRIVATE haniya_material_compiler)
  haniya_slang_runtime(SmoothingTests)
  add_test(NAME Smoothing COMMAND SmoothingTests ${validation_args})
  set_tests_properties(Smoothing PROPERTIES SKIP_RETURN_CODE 77 ENVIRONMENT "${validation_env}" RUN_SERIAL TRUE)
  add_executable(SmoothingSceneTests Tests/Contracts/SmoothingSceneTests.cpp)
  target_link_libraries(SmoothingSceneTests PRIVATE haniya_material_compiler)
  haniya_slang_runtime(SmoothingSceneTests)
  add_test(NAME SmoothingScene COMMAND SmoothingSceneTests ${validation_args})
  set_tests_properties(SmoothingScene PROPERTIES SKIP_RETURN_CODE 77 ENVIRONMENT "${validation_env}" RUN_SERIAL TRUE)
  add_executable(BackgroundTests Tests/Contracts/BackgroundTests.cpp)
  target_link_libraries(BackgroundTests PRIVATE haniya_material_compiler)
  haniya_slang_runtime(BackgroundTests)
  add_test(NAME Background COMMAND BackgroundTests ${validation_args})
  set_tests_properties(Background PROPERTIES SKIP_RETURN_CODE 77 ENVIRONMENT "${validation_env}" RUN_SERIAL TRUE)
  add_executable(BendTests Tests/Contracts/BendTests.cpp)
  target_link_libraries(BendTests PRIVATE haniya_material_compiler)
  haniya_slang_runtime(BendTests)
  add_test(NAME Bend COMMAND BendTests ${validation_args})
  set_tests_properties(Bend PROPERTIES SKIP_RETURN_CODE 77 ENVIRONMENT "${validation_env}" RUN_SERIAL TRUE)
  if(HANIYA_GRAPHICS_TESTS)
    add_executable(WindowTests Tests/Contracts/WindowTests.cpp)
    target_link_libraries(WindowTests PRIVATE haniya_gpu haniya_platform SDL3::SDL3-static)
    add_test(NAME Window COMMAND WindowTests ${validation_args})
    set_tests_properties(Window PROPERTIES ENVIRONMENT "${validation_env}" RUN_SERIAL TRUE)
  endif()
endif()

# G01 trial: the same workload on haniya_gpu and NVRHI (D-003). Off by default; fetches NVRHI.
option(HANIYA_RHI_TRIAL "Build the haniya_gpu versus NVRHI comparison" OFF)
if(HANIYA_RHI_TRIAL)
  set(NVRHI_WITH_DX12 OFF CACHE BOOL "" FORCE)
  set(NVRHI_WITH_DX11 OFF CACHE BOOL "" FORCE)
  set(NVRHI_INSTALL OFF CACHE BOOL "" FORCE)
  set(NVRHI_FETCH_VULKAN_HEADERS OFF CACHE BOOL "" FORCE)
  FetchContent_Declare(nvrhi
    URL https://codeload.github.com/NVIDIAGameWorks/nvrhi/tar.gz/648f745142a929a1a61c91799a3be1f6969bbcf8
    URL_HASH SHA256=acde87c5a72199eae1335df8c2e421c3ca59cebbf240dd86282274d0e758a9ce)
  FetchContent_MakeAvailable(nvrhi)
  add_executable(RhiTrial Tests/Trials/RhiTrial.cpp Tests/Trials/RhiOwn.cpp Tests/Trials/RhiNvrhi.cpp)
  target_link_libraries(RhiTrial PRIVATE haniya_gpu haniya_shaders nvrhi nvrhi_vk Vulkan::Headers)
  target_compile_definitions(RhiTrial PRIVATE "HANIYA_TRIAL_DIR=\"${PROJECT_SOURCE_DIR}/Tests/Trials\"")
  target_compile_features(RhiTrial PRIVATE cxx_std_20)
  haniya_slang_runtime(RhiTrial)
endif()
