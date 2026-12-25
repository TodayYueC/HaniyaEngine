# M1-D: Project-level C++20 native extension C11 ABI & dynamic library loader.
add_library(haniya_ext_headers INTERFACE)
target_include_directories(haniya_ext_headers INTERFACE "${CMAKE_CURRENT_SOURCE_DIR}/Engine/Extensions/include")
target_compile_features(haniya_ext_headers INTERFACE cxx_std_20)

add_library(haniya_extensions STATIC
  Engine/Extensions/Loader.cpp
  Engine/Extensions/Bridge.cpp
  Engine/Extensions/WorldAccess.cpp
  Engine/Extensions/ContentSink.cpp
  Engine/Extensions/ContentKeep.cpp
  Engine/Extensions/ContentView.cpp
  Engine/Extensions/RigView.cpp
  Engine/Extensions/Events.cpp
  Engine/Extensions/NativeParts.cpp
  Engine/Extensions/Contents.cpp)
target_include_directories(haniya_extensions PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/Engine/Extensions/include")
target_link_libraries(haniya_extensions PUBLIC haniya_script haniya_import PRIVATE ${CMAKE_DL_LIBS})
if(MSVC)
  target_compile_options(haniya_extensions PRIVATE /W4 /permissive- /utf-8)
else()
  target_compile_options(haniya_extensions PRIVATE -Wall -Wextra -Wpedantic)
endif()

if(BUILD_TESTING)
  add_library(SampleExtension MODULE Tests/Contracts/SampleExtension.cpp)
  target_link_libraries(SampleExtension PRIVATE haniya_ext_headers)
  set_target_properties(SampleExtension PROPERTIES PREFIX "")

  add_library(ContentExtension MODULE Tests/Contracts/ContentExtension.cpp)
  target_link_libraries(ContentExtension PRIVATE haniya_ext_headers)
  set_target_properties(ContentExtension PROPERTIES PREFIX "")
  add_executable(ExtensionContentTests Tests/Contracts/ExtensionContentTests.cpp)
  target_link_libraries(ExtensionContentTests PRIVATE haniya_runtime)
  add_test(NAME ExtensionContent COMMAND ExtensionContentTests $<TARGET_FILE:ContentExtension> "${CMAKE_CURRENT_SOURCE_DIR}/Tests/Fixtures")

  foreach(package score blob)  # Libraries of Tests/Fixtures/Packages.
    add_library(test_${package} MODULE Tests/Fixtures/Packages/library.cpp)
    target_link_libraries(test_${package} PRIVATE haniya_ext_headers)
    set_target_properties(test_${package} PROPERTIES PREFIX "")
  endforeach()
  target_compile_definitions(test_score PRIVATE RUNTIME_PACKAGE)

  foreach(bad_idx 1 2 3 4 5 6)
    add_library(BadExtension${bad_idx} MODULE Tests/Contracts/BadExtension.cpp)
    target_link_libraries(BadExtension${bad_idx} PRIVATE haniya_ext_headers)
    target_compile_definitions(BadExtension${bad_idx} PRIVATE BAD_MODE=${bad_idx})
    set_target_properties(BadExtension${bad_idx} PROPERTIES PREFIX "")
  endforeach()

  add_executable(ExtensionTests Tests/Contracts/ExtensionTests.cpp)
  target_link_libraries(ExtensionTests PRIVATE haniya_runtime)
  add_test(NAME Extensions COMMAND ExtensionTests
    $<TARGET_FILE:SampleExtension>
    $<TARGET_FILE:BadExtension1>
    $<TARGET_FILE:BadExtension2>
    $<TARGET_FILE:BadExtension3>
    $<TARGET_FILE:BadExtension4>
    $<TARGET_FILE:BadExtension5>
    $<TARGET_FILE:BadExtension6>)
endif()

add_subdirectory(Samples/Games/Starter/Extensions)
