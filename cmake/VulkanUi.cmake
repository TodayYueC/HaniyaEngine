# Editor only. Load backend entry points from the engine instance, not a linked Vulkan SDK.
add_library(haniya_vulkan_ui STATIC
  Apps/Studio/VulkanUi.cpp Apps/Studio/VulkanUi.hpp
  "${imgui_SOURCE_DIR}/backends/imgui_impl_sdl3.cpp"
  "${imgui_SOURCE_DIR}/backends/imgui_impl_vulkan.cpp")
# The backend detects volk.h and disables its private loader if included in the same TU.
set_target_properties(haniya_vulkan_ui PROPERTIES UNITY_BUILD OFF)
target_compile_features(haniya_vulkan_ui PUBLIC cxx_std_20)
target_include_directories(haniya_vulkan_ui PUBLIC "${PROJECT_SOURCE_DIR}/Apps/Studio"
  PRIVATE "${PROJECT_SOURCE_DIR}/Engine/Gpu")
target_include_directories(haniya_vulkan_ui SYSTEM PRIVATE "${volk_SOURCE_DIR}" "${vma_SOURCE_DIR}/include")
target_compile_definitions(haniya_vulkan_ui PRIVATE
  VK_NO_PROTOTYPES IMGUI_IMPL_VULKAN_NO_PROTOTYPES
  VMA_STATIC_VULKAN_FUNCTIONS=0 VMA_DYNAMIC_VULKAN_FUNCTIONS=1)
target_link_libraries(haniya_vulkan_ui PUBLIC haniya_gpu haniya_imgui
  PRIVATE Vulkan::Headers SDL3::SDL3-static)
