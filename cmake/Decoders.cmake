# Source-format compatibility for v1 projects. No playback or graphics device.
FetchContent_Declare(stb
  URL https://codeload.github.com/nothings/stb/tar.gz/f0569113c93ad095470c54bf34a17b36646bbbb5
  URL_HASH SHA256=4d05c96640ae3a8cbdafdad8d344b50ce610802f78aee80154acdb8e266282e0
  SOURCE_SUBDIR unused)
# stb_vorbis alone comes from a later commit than the rest of stb: it holds the fixes for broken
# headers (heap overflows, frees of uninitialised pointers). Its licence is the one of stb.
FetchContent_Declare(stb_vorbis
  URL https://raw.githubusercontent.com/nothings/stb/142a31d651b375e93e1c43db82b1c9b49d59c126/stb_vorbis.c
      https://cdn.jsdelivr.net/gh/nothings/stb@142a31d651b375e93e1c43db82b1c9b49d59c126/stb_vorbis.c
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
FetchContent_Declare(ogg
  URL https://codeload.github.com/xiph/ogg/tar.gz/refs/tags/v1.3.6
  URL_HASH SHA256=95b643da661155d79db9de2fca55daed3a8d491039829def246aacb3d9201c81
  SOURCE_SUBDIR unused)
FetchContent_Declare(vorbis
  URL https://codeload.github.com/xiph/vorbis/tar.gz/refs/tags/v1.3.7
  URL_HASH SHA256=270c76933d0934e42c5ee0a54a36280e2d87af1de3cc3e584806357e237afd13
  SOURCE_SUBDIR unused)
FetchContent_Declare(opus
  URL https://codeload.github.com/xiph/opus/tar.gz/refs/tags/v1.6.1
  URL_HASH SHA256=bf0b97ec7a65890b8db90ef94c4d6c18de12584c3085031953a10986f5917745
  SOURCE_SUBDIR unused)
FetchContent_MakeAvailable(stb stb_vorbis cgltf dr_libs ogg vorbis opus)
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

# libvorbis without its encoder settings and file reader; of libogg only the bits of a packet.
set(vorbis_sources mdct smallft block envelope window lsp lpc analysis synthesis psy info floor1 floor0 res0 mapping0 registry codebook sharedbook lookup bitrate)
list(TRANSFORM vorbis_sources PREPEND "${vorbis_SOURCE_DIR}/lib/")
list(TRANSFORM vorbis_sources APPEND ".c")
add_library(haniya_vorbis STATIC ${vorbis_sources} "${ogg_SOURCE_DIR}/src/bitwise.c")
foreach(size 16 32 64)
  set(SIZE${size} int${size}_t)
  set(USIZE${size} uint${size}_t)
endforeach()
foreach(header INTTYPES STDINT SYS_TYPES)
  set(INCLUDE_${header}_H 1)
endforeach()
configure_file("${ogg_SOURCE_DIR}/include/ogg/config_types.h.in" "${PROJECT_BINARY_DIR}/generated/ogg/ogg/config_types.h" @ONLY)
target_include_directories(haniya_vorbis SYSTEM PUBLIC "${vorbis_SOURCE_DIR}/include" "${ogg_SOURCE_DIR}/include" "${PROJECT_BINARY_DIR}/generated/ogg")
target_include_directories(haniya_vorbis PRIVATE "${vorbis_SOURCE_DIR}/lib")
if(MSVC)
  target_compile_options(haniya_vorbis PRIVATE /W0)
else()
  target_compile_options(haniya_vorbis PRIVATE -w)
  target_link_libraries(haniya_vorbis PRIVATE m)
endif()

# libopus from its own lists of files, without what is written for single processors: a sound decodes hundreds of times
# faster than it plays anyway.
set(opus_sources)
foreach(part "celt;CELT_SOURCES" "silk;SILK_SOURCES" "silk;SILK_SOURCES_FLOAT" "opus;OPUS_SOURCES" "opus;OPUS_SOURCES_FLOAT")
  list(GET part 0 file)
  list(GET part 1 list)
  file(READ "${opus_SOURCE_DIR}/${file}_sources.mk" text)
  string(REGEX MATCH "(^|\n)${list} *= *\\\\\r?\n(([^\n]*\\\\\r?\n)*[^\n]*)" found "${text}")
  string(REGEX MATCHALL "[A-Za-z0-9_/]+\\.c" files "${CMAKE_MATCH_2}")
  if(NOT files)
    message(FATAL_ERROR "Review ${list} in ${file}_sources.mk of opus")
  endif()
  list(APPEND opus_sources ${files})
endforeach()
list(TRANSFORM opus_sources PREPEND "${opus_SOURCE_DIR}/")
add_library(haniya_opus STATIC ${opus_sources})
target_include_directories(haniya_opus SYSTEM PUBLIC "${opus_SOURCE_DIR}/include")
target_include_directories(haniya_opus PRIVATE "${opus_SOURCE_DIR}" "${opus_SOURCE_DIR}/celt" "${opus_SOURCE_DIR}/silk" "${opus_SOURCE_DIR}/silk/float")
target_compile_definitions(haniya_opus PRIVATE OPUS_BUILD ENABLE_HARDENING PACKAGE_VERSION="1.6.1")
if(MSVC)
  target_compile_definitions(haniya_opus PRIVATE USE_ALLOCA)
  cmake_path(NATIVE_PATH opus_SOURCE_DIR opus_folder)
  target_compile_options(haniya_opus PRIVATE /W0 "/d1trimfile:${opus_folder}\\")  # What it checks names its file: no folder of this computer in a game.
else()
  target_compile_definitions(haniya_opus PRIVATE VAR_ARRAYS HAVE_LRINT HAVE_LRINTF)
  target_compile_options(haniya_opus PRIVATE -w)
  target_link_libraries(haniya_opus PRIVATE m)
endif()
set_target_properties(haniya_opus haniya_vorbis haniya_codecs PROPERTIES POSITION_INDEPENDENT_CODE ON)  # The package audio-streaming holds them, too.

# Wuffs is one file: its own header, and with WUFFS_IMPLEMENTATION the code of the modules that are named.
include("${CMAKE_CURRENT_LIST_DIR}/FetchFiles.cmake")
haniya_fetch_files(wuffs https://raw.githubusercontent.com/google/wuffs-mirror-release-c/04a296e3ba98e00bcf0476f23a996e409eddc5c6
  release/c/wuffs-v0.4.c 5b2475dcc2488cace29dc9e62d94b509c2176b8a5e0529387c8c4d369784ad6b
  LICENSE f8ac2c75e7f629a87565c80d61ff9fe5aa15cdea0bda997d52a4dc13fdbd19cb)
add_library(haniya_wuffs STATIC Engine/Import/Wuffs.c)
target_include_directories(haniya_wuffs SYSTEM PUBLIC "${wuffs_SOURCE_DIR}/release/c")
if(MSVC)
  target_compile_options(haniya_wuffs PRIVATE /W0)
else()
  target_compile_options(haniya_wuffs PRIVATE -w)
endif()

add_library(haniya_decode STATIC Engine/Glb.cpp Engine/Obj.cpp Engine/AssetInspection.cpp Audio/Mixer.cpp)
target_link_libraries(haniya_decode PUBLIC haniya_core haniya_assets PRIVATE haniya_codecs)
add_library(haniya_import STATIC Engine/Import/Import.cpp Engine/Import/Operators.cpp Engine/Import/Image.cpp Engine/Import/ImageParts.cpp Engine/Import/Pictures.cpp Engine/Import/Hdr.cpp Engine/Import/Surface.cpp Engine/Import/Unmapped.cpp Engine/Import/Modules.cpp
  Engine/Import/Sound.cpp Engine/Import/Ogg.cpp Engine/Import/Vorbis.cpp Engine/Import/Opus.cpp Engine/Import/Join.cpp Engine/Import/Wave.c Engine/Import/Font.cpp Engine/Import/OutlineFont.cpp Engine/Import/Obj.cpp Engine/Import/Mtl.cpp
  Engine/Import/Gltf.cpp Engine/Import/GltfMesh.cpp Engine/Import/GltfRig.cpp Engine/Import/GltfMaterial.cpp Engine/Import/GltfPacked.cpp Engine/Import/GltfData.cpp Engine/Import/GltfWrite.cpp Engine/Import/GltfWriteRig.cpp Engine/Import/Extras.cpp Engine/Import/Png.c)
target_include_directories(haniya_import PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/Engine/Import/include")
target_link_libraries(haniya_import PUBLIC haniya_assets haniya_content PRIVATE haniya_codecs haniya_vorbis haniya_opus haniya_wuffs haniya_meshopt nlohmann_json::nlohmann_json ${CMAKE_DL_LIBS})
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
  add_executable(SoundFormatTests Tests/Contracts/SoundFormatTests.cpp)
  target_link_libraries(SoundFormatTests PRIVATE haniya_import)
  add_test(NAME SoundFormats COMMAND SoundFormatTests "${PROJECT_SOURCE_DIR}/Tests/Fixtures")
  add_executable(OpusTests Tests/Contracts/OpusTests.cpp)
  target_link_libraries(OpusTests PRIVATE haniya_import haniya_opus)
  add_test(NAME Opus COMMAND OpusTests)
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
  add_executable(RigTests Tests/Contracts/RigTests.cpp)
  target_link_libraries(RigTests PRIVATE haniya_import)
  add_dependencies(RigTests haniya_formats)
  add_test(NAME Rigs COMMAND RigTests "${PROJECT_SOURCE_DIR}/Tests/Fixtures/Formats")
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
