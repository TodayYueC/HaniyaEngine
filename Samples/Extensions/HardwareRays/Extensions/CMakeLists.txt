# On its own: cmake -S . -B build && cmake --build build --config Release, then put the library beside this file.
cmake_minimum_required(VERSION 3.24)
if(NOT TARGET haniya_ext_vulkan)
  project(hardware_rays LANGUAGES CXX)
  find_path(VULKAN_HEADERS vulkan/vulkan.h HINTS "$ENV{VULKAN_SDK}/include" "$ENV{VULKAN_SDK}/Include" REQUIRED)
  add_library(haniya_ext_vulkan INTERFACE)
  target_include_directories(haniya_ext_vulkan INTERFACE "${CMAKE_CURRENT_SOURCE_DIR}/../../../../Engine/Extensions/include" "${VULKAN_HEADERS}")
  target_compile_features(haniya_ext_vulkan INTERFACE cxx_std_20)
endif()

add_library(hardware_rays MODULE hardware_rays.cpp Rays.cpp Wires.cpp)
target_link_libraries(hardware_rays PRIVATE haniya_ext_vulkan)
set_target_properties(hardware_rays PROPERTIES
  PREFIX ""
  LIBRARY_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/extensions"
  RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/extensions")
if(MSVC)
  target_compile_options(hardware_rays PRIVATE /W4 /permissive- /utf-8)
else()
  target_compile_options(hardware_rays PRIVATE -Wall -Wextra -Wpedantic)
endif()
