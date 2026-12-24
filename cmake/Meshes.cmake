# meshoptimizer: what makes meshes cheaper to draw. Compiled directly; its own CMake project is not used.
FetchContent_Declare(meshoptimizer
  URL https://codeload.github.com/zeux/meshoptimizer/tar.gz/refs/tags/v1.3
  URL_HASH SHA256=ca4f47d451201593904b9e3067fa54b65db94bc34ab5173864950862b748a145
  SOURCE_SUBDIR unused)
FetchContent_MakeAvailable(meshoptimizer)
add_library(haniya_meshopt STATIC "${meshoptimizer_SOURCE_DIR}/src/allocator.cpp" "${meshoptimizer_SOURCE_DIR}/src/indexgenerator.cpp"
  "${meshoptimizer_SOURCE_DIR}/src/simplifier.cpp" "${meshoptimizer_SOURCE_DIR}/src/vcacheoptimizer.cpp"
  "${meshoptimizer_SOURCE_DIR}/src/indexcodec.cpp" "${meshoptimizer_SOURCE_DIR}/src/vertexcodec.cpp" "${meshoptimizer_SOURCE_DIR}/src/vertexfilter.cpp")
target_include_directories(haniya_meshopt SYSTEM PUBLIC "${meshoptimizer_SOURCE_DIR}/src")
if(MSVC)
  target_compile_options(haniya_meshopt PRIVATE /W0)
else()
  target_compile_options(haniya_meshopt PRIVATE -w)
endif()
