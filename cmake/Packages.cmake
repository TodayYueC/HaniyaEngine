# The optional packages of Packages/: beside haniya in packages/<folder>, where projects find them.
function(haniya_package folder target)
  set(source "${CMAKE_CURRENT_SOURCE_DIR}/Packages/${folder}")
  set(place "$<TARGET_FILE_DIR:haniya>/packages/${folder}")
  file(GLOB_RECURSE files CONFIGURE_DEPENDS RELATIVE "${source}" "${source}/src/*" "${source}/examples/*" "${source}/*.md" "${source}/*.txt" "${source}/package.haniya")
  set(copies)
  foreach(file ${files})
    list(APPEND copies COMMAND ${CMAKE_COMMAND} -E copy_if_different "${source}/${file}" "${place}/${file}")
  endforeach()
  foreach(extra ${ARGN})  # Licences of what the library is made of: <file>=<name>
    string(REPLACE "=" ";" pair "${extra}")
    list(GET pair 0 from)
    list(GET pair 1 to)
    list(APPEND copies COMMAND ${CMAKE_COMMAND} -E copy_if_different "${from}" "${place}/${to}")
  endforeach()
  set(sources ${files})
  list(TRANSFORM sources PREPEND "${source}/")
  if(target)
    set_target_properties(${target} PROPERTIES PREFIX "")
    target_link_libraries(${target} PRIVATE haniya_ext_headers)
    if(MSVC)
      target_compile_options(${target} PRIVATE /W4 /permissive- /utf-8)
    else()
      target_compile_options(${target} PRIVATE -Wall -Wextra)
      # Only its two entries are seen from outside. Templates that others see keep a library loaded for ever.
      set_target_properties(${target} PROPERTIES CXX_VISIBILITY_PRESET hidden VISIBILITY_INLINES_HIDDEN ON)
      target_link_options(${target} PRIVATE -static-libstdc++ -static-libgcc $<$<PLATFORM_ID:Linux>:-Wl,--exclude-libs,ALL> $<$<NOT:$<CONFIG:Debug>>:-s>)
    endif()
    list(APPEND copies COMMAND ${CMAKE_COMMAND} -E copy_if_different "$<TARGET_FILE:${target}>" "${place}/")
  endif()
  set(stamp "${PROJECT_BINARY_DIR}/package-${folder}-$<CONFIG>.txt")
  add_custom_command(OUTPUT "${stamp}" ${copies} COMMAND ${CMAKE_COMMAND} -E touch "${stamp}" DEPENDS ${sources} ${target} VERBATIM)
  add_custom_target(package_${folder} ALL DEPENDS "${stamp}")
  install(DIRECTORY "${place}/" DESTINATION "packages/${folder}" COMPONENT Kit USE_SOURCE_PERMISSIONS)
endfunction()

# Jolt, by the same options everywhere: the same game gives the same result on every computer.
FetchContent_Declare(jolt
  URL https://github.com/jrouwe/JoltPhysics/archive/refs/tags/v5.7.0.tar.gz
  URL_HASH SHA256=9a0a405f2375dc4bd9f72486c56e1cbc7794c6a62e42fc48fadea45dfc93dacc
  SOURCE_SUBDIR unused)
FetchContent_MakeAvailable(jolt)
file(GLOB_RECURSE jolt_sources "${jolt_SOURCE_DIR}/Jolt/*.cpp")
add_library(haniya_jolt STATIC ${jolt_sources})
target_include_directories(haniya_jolt SYSTEM PUBLIC "${jolt_SOURCE_DIR}")
target_compile_features(haniya_jolt PUBLIC cxx_std_20)
target_compile_definitions(haniya_jolt PUBLIC JPH_CROSS_PLATFORM_DETERMINISTIC JPH_OBJECT_LAYER_BITS=32 $<$<CONFIG:Debug>:JPH_ENABLE_ASSERTS>)
set_target_properties(haniya_jolt PROPERTIES POSITION_INDEPENDENT_CODE ON CXX_VISIBILITY_PRESET hidden)
if(CMAKE_SYSTEM_PROCESSOR MATCHES "AMD64|x86_64")
  target_compile_definitions(haniya_jolt PUBLIC JPH_USE_SSE4_1 JPH_USE_SSE4_2)  # Every computer with Vulkan 1.3 has them.
endif()
if(MSVC)
  target_compile_options(haniya_jolt PRIVATE /W0 PUBLIC /fp:precise /bigobj)
else()
  target_compile_options(haniya_jolt PRIVATE -w PUBLIC -ffp-contract=off)
  if(CMAKE_SYSTEM_PROCESSOR MATCHES "AMD64|x86_64")
    target_compile_options(haniya_jolt PUBLIC -msse4.2 -mpopcnt)
  endif()
endif()

haniya_fetch_files(vhacd https://raw.githubusercontent.com/kmammou/v-hacd/22ec20a7f8ea221ab600df869369b9c6a258cb10
  include/VHACD.h 02314c575909d656dc67d6e3c38cefc49c4403e8ca1dcb0ab4b05800cee61e1c
  LICENSE 245c933225f5bd28a10336137b26f1f86551b6b1d29f804253eb5e1d73744c2e)

file(GLOB physics_jolt_sources CONFIGURE_DEPENDS Packages/physics-jolt/native/*.cpp Packages/physics-jolt/native/*.hpp)
add_library(physics_jolt MODULE ${physics_jolt_sources})
target_include_directories(physics_jolt SYSTEM PRIVATE "${vhacd_SOURCE_DIR}/include")
target_link_libraries(physics_jolt PRIVATE haniya_jolt)
target_compile_definitions(physics_jolt PRIVATE _ENABLE_EXTENDED_ALIGNED_STORAGE)  # Vectors of 16 bytes in std::map with MSVC.
if(UNIX)
  find_package(Threads REQUIRED)
  target_link_libraries(physics_jolt PRIVATE Threads::Threads)
endif()
haniya_package(physics-jolt physics_jolt "${jolt_SOURCE_DIR}/LICENSE=licenses/JoltPhysics.txt" "${vhacd_SOURCE_DIR}/LICENSE=licenses/V-HACD.txt")

file(GLOB animation_gltf_sources CONFIGURE_DEPENDS Packages/animation-gltf/native/*.cpp Packages/animation-gltf/native/*.hpp)
add_library(animation_gltf MODULE ${animation_gltf_sources})
target_compile_options(animation_gltf PRIVATE $<IF:$<CXX_COMPILER_ID:MSVC>,/fp:precise,-ffp-contract=off>)  # The same bits everywhere.
haniya_package(animation-gltf animation_gltf)

FetchContent_Declare(box2d
  URL https://github.com/erincatto/box2d/archive/refs/tags/v3.2.0.tar.gz
  URL_HASH SHA256=ffec747b27a2267016f8d0240d658c82d187fb2271fa0f69fcbe53fbc067180d
  SOURCE_SUBDIR unused)
FetchContent_MakeAvailable(box2d)
file(GLOB box2d_sources "${box2d_SOURCE_DIR}/src/*.c")
if(MSVC AND MSVC_VERSION LESS 1939)  # Its swap asks for __typeof__, which came with Visual Studio 17.9.
  file(READ "${box2d_SOURCE_DIR}/src/dynamic_tree.c" text)
  string(REPLACE "#include \"core.h\"" [[#include "core.h"
#include <string.h>
#undef B2_SWAP
#define B2_SWAP( x, y ) do { char held[sizeof( x )]; memcpy( held, &( x ), sizeof( x ) ); memmove( &( x ), &( y ), sizeof( x ) ); memcpy( &( y ), held, sizeof( x ) ); } while ( 0 )]] text "${text}")
  file(CONFIGURE OUTPUT "${PROJECT_BINARY_DIR}/box2d/dynamic_tree.c" CONTENT "${text}" @ONLY)
  list(REMOVE_ITEM box2d_sources "${box2d_SOURCE_DIR}/src/dynamic_tree.c")
  list(APPEND box2d_sources "${PROJECT_BINARY_DIR}/box2d/dynamic_tree.c")
endif()
add_library(haniya_box2d STATIC ${box2d_sources})
target_include_directories(haniya_box2d SYSTEM PUBLIC "${box2d_SOURCE_DIR}/include" PRIVATE "${box2d_SOURCE_DIR}/src")
set_target_properties(haniya_box2d PROPERTIES C_STANDARD 17 C_EXTENSIONS ON POSITION_INDEPENDENT_CODE ON C_VISIBILITY_PRESET hidden)
if(MSVC)
  target_compile_options(haniya_box2d PRIVATE /W0 /fp:precise)
  if(CMAKE_SYSTEM_PROCESSOR MATCHES "AMD64|x86_64")  # Asked for at run time.
    set_source_files_properties("${box2d_SOURCE_DIR}/src/contact_solver_w8.c" PROPERTIES COMPILE_OPTIONS "/arch:AVX2")
  endif()
else()
  target_compile_options(haniya_box2d PRIVATE -w -ffp-contract=off)
endif()

file(GLOB physics_box2d_sources CONFIGURE_DEPENDS Packages/physics-box2d/native/*.cpp Packages/physics-box2d/native/*.hpp)
add_library(physics_box2d MODULE ${physics_box2d_sources})
target_link_libraries(physics_box2d PRIVATE haniya_box2d)
haniya_package(physics-box2d physics_box2d "${box2d_SOURCE_DIR}/LICENSE=licenses/Box2D.txt")
