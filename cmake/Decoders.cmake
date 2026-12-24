# Source-format compatibility for v1 projects. No playback or graphics device.
FetchContent_Declare(stb
  URL https://codeload.github.com/nothings/stb/tar.gz/f0569113c93ad095470c54bf34a17b36646bbbb5
  URL_HASH SHA256=4d05c96640ae3a8cbdafdad8d344b50ce610802f78aee80154acdb8e266282e0
  SOURCE_SUBDIR unused)
# stb_vorbis alone comes from a later commit than the rest of stb: it holds the fixes for broken
# headers (heap overflows, frees of uninitialised pointers). Its licence is the one of stb.
FetchContent_Declare(stb_vorbis
  URL https://raw.githubusercontent.com/nothings/stb/142a31d651b375e93e1c43db82b1c9b49d59c126/stb_vorbis.c
  URL_HASH SHA256=e2de39615080a5b3bbfe7e0457c28b3f8d577a8251d4e8cfb91474284c5446c2
  DOWNLOAD_NO_EXTRACT TRUE
  SOURCE_SUBDIR unused)
FetchContent_Declare(cgltf
  URL https://codeload.github.com/jkuhlmann/cgltf/tar.gz/refs/tags/v1.15
  URL_HASH SHA256=84e352092e5cd6aab7f66de62ddb66beb5e6f18d412ca9d12950d7a55bfef25a
  SOURCE_SUBDIR unused)
FetchContent_Declare(dr_libs
  URL https://codeload.github.com/mackron/dr_libs/tar.gz/dfbebc36e7a17a0f9511798c1bd77d96f0e74413
  URL_HASH SHA256=3b985f8c14fd34718ba209f8df265f49bdbd0800e51b6fec559e4ecfd98d2261
  SOURCE_SUBDIR unused)
FetchContent_MakeAvailable(stb stb_vorbis cgltf dr_libs)
# cgltf embeds jsmn; its copyright is in the header rather than the top-level license.
file(READ "${cgltf_SOURCE_DIR}/cgltf.h" cgltf_header)
string(FIND "${cgltf_header}" "Copyright (c) 2010 Serge A. Zaitsev" start)
if(start EQUAL -1)
  message(FATAL_ERROR "Review the embedded jsmn license in cgltf.h")
endif()
string(SUBSTRING "${cgltf_header}" ${start} -1 jsmn)
string(FIND "${jsmn}" "*/" end)
string(SUBSTRING "${jsmn}" 0 ${end} jsmn)
unset(cgltf_header)
file(CONFIGURE OUTPUT "${PROJECT_BINARY_DIR}/jsmn.txt" CONTENT "@jsmn@\n" @ONLY)

add_library(haniya_codecs STATIC Engine/Codecs.c "${stb_vorbis_SOURCE_DIR}/stb_vorbis.c")
# The folder of stb_vorbis comes first, because stb holds an older copy.
target_include_directories(haniya_codecs SYSTEM PUBLIC
  "${stb_vorbis_SOURCE_DIR}" "${stb_SOURCE_DIR}" "${cgltf_SOURCE_DIR}" "${dr_libs_SOURCE_DIR}")
if(MSVC)
  target_compile_options(haniya_codecs PRIVATE /W0)
else()
  target_compile_options(haniya_codecs PRIVATE -w)
  target_link_libraries(haniya_codecs PRIVATE m)
endif()

add_library(haniya_decode STATIC Engine/Glb.cpp Engine/Obj.cpp Engine/AssetInspection.cpp Audio/Mixer.cpp)
target_link_libraries(haniya_decode PUBLIC haniya_core haniya_assets PRIVATE haniya_codecs)
add_library(haniya_import STATIC Engine/Import/Import.cpp Engine/Import/Operators.cpp Engine/Import/Image.cpp Engine/Import/ImageParts.cpp Engine/Import/Surface.cpp Engine/Import/Modules.cpp
  Engine/Import/Sound.cpp Engine/Import/Ogg.cpp Engine/Import/Wave.c Engine/Import/Font.cpp Engine/Import/Obj.cpp Engine/Import/Mtl.cpp
  Engine/Import/Gltf.cpp Engine/Import/GltfMesh.cpp Engine/Import/GltfMaterial.cpp Engine/Import/GltfPacked.cpp Engine/Import/GltfData.cpp Engine/Import/GltfWrite.cpp Engine/Import/Extras.cpp Engine/Import/Png.c)
target_include_directories(haniya_import PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/Engine/Import/include")
target_link_libraries(haniya_import PUBLIC haniya_assets haniya_content PRIVATE haniya_codecs haniya_meshopt nlohmann_json::nlohmann_json ${CMAKE_DL_LIBS})
if(HANIYA_BUILD_TOOLS)
  add_executable(contentc Tools/Content.cpp)
  target_link_libraries(contentc PRIVATE haniya_import nlohmann_json::nlohmann_json)
  install(TARGETS contentc RUNTIME DESTINATION . COMPONENT Tools)
endif()
add_library(haniya_modelimport STATIC Graphics/ModelImport.cpp)
target_link_libraries(haniya_modelimport PUBLIC haniya_render PRIVATE haniya_decode)
target_include_directories(haniya_modelimport PUBLIC ${PROJECT_SOURCE_DIR})

if(BUILD_TESTING)
  add_executable(ContentTests Tests/Contracts/ContentTests.cpp)
  target_link_libraries(ContentTests PRIVATE haniya_import)
  add_test(NAME Content COMMAND ContentTests "${PROJECT_SOURCE_DIR}/Samples" "${PROJECT_BINARY_DIR}/content-test")
  add_executable(FormatTests Tests/Contracts/FormatTests.cpp)
  target_link_libraries(FormatTests PRIVATE haniya_import)
  target_include_directories(FormatTests SYSTEM PRIVATE "${stb_SOURCE_DIR}")
  add_test(NAME Formats COMMAND FormatTests "${PROJECT_SOURCE_DIR}/Tests/Fixtures" "${PROJECT_SOURCE_DIR}/Samples")
  add_executable(ModuleFormatTests Tests/Contracts/ModuleFormatTests.cpp)
  target_link_libraries(ModuleFormatTests PRIVATE haniya_import)
  add_dependencies(FormatTests haniya_formats)
  add_dependencies(ModuleFormatTests haniya_formats)
  add_test(NAME ModuleFormats COMMAND ModuleFormatTests "${PROJECT_SOURCE_DIR}/Tests/Fixtures/Formats")
  add_executable(FontFormatTests Tests/Contracts/FontFormatTests.cpp)
  target_link_libraries(FontFormatTests PRIVATE haniya_import)
  add_dependencies(FontFormatTests haniya_formats)
  add_test(NAME FontFormats COMMAND FontFormatTests "${PROJECT_SOURCE_DIR}/Tests/Fixtures/Formats")
  add_executable(ModelFileTests Tests/Contracts/ModelFileTests.cpp)
  target_link_libraries(ModelFileTests PRIVATE haniya_import)
  add_dependencies(ModelFileTests haniya_formats)
  add_test(NAME ModelFiles COMMAND ModelFileTests "${PROJECT_SOURCE_DIR}/Tests/Fixtures/Formats")
  add_executable(GltfExtensionTests Tests/Contracts/GltfExtensionTests.cpp)
  target_link_libraries(GltfExtensionTests PRIVATE haniya_import)
  add_dependencies(GltfExtensionTests haniya_formats)
  add_test(NAME GltfExtensions COMMAND GltfExtensionTests "${PROJECT_SOURCE_DIR}/Tests/Fixtures/Formats")
  add_executable(ModelFormatTests Tests/Contracts/ModelFormatTests.cpp)
  target_link_libraries(ModelFormatTests PRIVATE haniya_import)
  add_test(NAME ModelFormats COMMAND ModelFormatTests)
  if(TARGET contentc)
    add_test(NAME ContentCommand COMMAND Python3::Interpreter "${PROJECT_SOURCE_DIR}/Tests/ContentCommand.py"
      $<TARGET_FILE:contentc> "${PROJECT_SOURCE_DIR}/Samples")
  endif()
  foreach(suite Glb Obj)
    add_executable(${suite}Tests Tests/${suite}Tests.cpp)
    target_link_libraries(${suite}Tests PRIVATE haniya_decode)
    add_test(NAME ${suite} COMMAND ${suite}Tests)
  endforeach()
endif()
