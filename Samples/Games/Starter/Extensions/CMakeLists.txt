cmake_minimum_required(VERSION 3.24)
if(NOT TARGET haniya_ext_headers)
  project(starter_ext LANGUAGES CXX)
  add_library(haniya_ext_headers INTERFACE)
  target_include_directories(haniya_ext_headers INTERFACE "${CMAKE_CURRENT_SOURCE_DIR}/../../../../Engine/Extensions/include")
  target_compile_features(haniya_ext_headers INTERFACE cxx_std_20)
endif()

add_library(starter_ext MODULE starter_ext.cpp)
target_link_libraries(starter_ext PRIVATE haniya_ext_headers)
set_target_properties(starter_ext PROPERTIES
  PREFIX ""
  LIBRARY_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/extensions"
  RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/extensions")
if(MSVC)
  target_compile_options(starter_ext PRIVATE /W4 /permissive- /utf-8)
else()
  target_compile_options(starter_ext PRIVATE -Wall -Wextra -Wpedantic)
endif()
