# SDL owns windows and event routing. Neither device creation nor audio startup
# belongs to the platform lifetime.
FetchContent_Declare(sdl3
  URL https://codeload.github.com/libsdl-org/SDL/tar.gz/refs/tags/release-3.4.22
  URL_HASH SHA256=57f2e10625fcc9190e3393d1c28dc9162e86c72414c50fff679d3e3c3519c349)
set(SDL_STATIC ON CACHE BOOL "" FORCE)
foreach(off SDL_SHARED SDL_TEST_LIBRARY SDL_EXAMPLES SDL_OPENGLES SDL_RENDER SDL_GPU SDL_CAMERA)
  set(${off} OFF CACHE BOOL "" FORCE)
endforeach()
if(vulkan_player OR HANIYA_BUILD_GL_COMPAT)
  set(SDL_AUDIO ON CACHE BOOL "" FORCE)
else()
  set(SDL_AUDIO OFF CACHE BOOL "" FORCE)
endif()
set(SDL_OPENGL ${HANIYA_RENDER_OPENGL} CACHE BOOL "" FORCE)
set(SDL_VULKAN ${HANIYA_RENDER_VULKAN} CACHE BOOL "" FORCE)
FetchContent_MakeAvailable(sdl3)
# MSVC expands SDL_ASSERT_FILE to the absolute path of the build worker.
# Keep release assertions, functions and line numbers, but omit the machine path.
if(MSVC)
  target_compile_definitions(SDL3-static PRIVATE "$<$<CONFIG:Release>:SDL_ASSERT_FILE=\"SDL3\">")
endif()

add_library(haniya_platform STATIC Engine/Platform/Window.cpp Engine/Platform/Gamepads.cpp)
target_include_directories(haniya_platform PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/Engine/Platform/include")
target_compile_definitions(haniya_platform PRIVATE HANIYA_RENDER_VULKAN=$<BOOL:${HANIYA_RENDER_VULKAN}>)
target_link_libraries(haniya_platform PUBLIC haniya_base PRIVATE SDL3::SDL3-static)
if(BUILD_TESTING)
  add_executable(PlatformTests Tests/Contracts/PlatformTests.cpp)
  target_link_libraries(PlatformTests PRIVATE haniya_platform SDL3::SDL3-static)
  add_test(NAME Platform COMMAND PlatformTests)
endif()
