# Decoders of image formats beyond those of Decoders.cmake, and what compresses textures. For tools and builds:
# a game holds what they made. Each library stands alone, so that a player can take those a game asks for.
include("${CMAKE_CURRENT_LIST_DIR}/FetchFiles.cmake")

FetchContent_Declare(libwebp
  URL https://codeload.github.com/webmproject/libwebp/tar.gz/refs/tags/v1.6.0
  URL_HASH SHA256=93a852c2b3efafee3723efd4636de855b46f9fe1efddd607e1f42f60fc8f2136
  SOURCE_SUBDIR unused)
FetchContent_Declare(openexr
  URL https://codeload.github.com/AcademySoftwareFoundation/openexr/tar.gz/refs/tags/v3.5.5
  URL_HASH SHA256=c31d62f76cec06f738d4521f4062b51977e3cf6fb2644a1d505de3d291d78e2d
  SOURCE_SUBDIR unused)
FetchContent_Declare(lunasvg
  URL https://codeload.github.com/sammycage/lunasvg/tar.gz/refs/tags/v3.5.0
  URL_HASH SHA256=1abf1472ee6c4d19797916e8cc3c2e4b628e0d81178ffac60bdb0d457e32c690
  SOURCE_SUBDIR unused)
FetchContent_Declare(brotli
  URL https://codeload.github.com/google/brotli/tar.gz/refs/tags/v1.2.1
  URL_HASH SHA256=98d35d11a78dc453aebb7d10c3748f3f73ff78c8267c0dc697b8631f67bf7e8f
  SOURCE_SUBDIR unused)
FetchContent_Declare(woff2
  URL https://codeload.github.com/google/woff2/tar.gz/refs/tags/v1.0.3
  URL_HASH SHA256=d57762026a77a83f85f6fac7b73fbf431e3258305cdfd8497447bad5b36f36c3
  SOURCE_SUBDIR unused)
FetchContent_Declare(ufbx
  URL https://codeload.github.com/ufbx/ufbx/tar.gz/refs/tags/v0.25.0
  URL_HASH SHA256=1520332d3d01cdcaf1b2a6856d619084ac23cc9bde2dfbc9871e1665d9622775
  SOURCE_SUBDIR unused)
FetchContent_Declare(pugixml
  URL https://codeload.github.com/zeux/pugixml/tar.gz/refs/tags/v1.16
  URL_HASH SHA256=357bcab8877dc9943f355d3a72daba1b053238ba955f50fa81586afb65090219
  SOURCE_SUBDIR unused)
FetchContent_Declare(draco
  URL https://codeload.github.com/google/draco/tar.gz/refs/tags/1.5.9
  URL_HASH SHA256=5b84e0e212ccc7b03ace681760a65a66fe2481a5f54df65154cfc8f0cbb87148
  SOURCE_SUBDIR unused)
FetchContent_MakeAvailable(libwebp openexr lunasvg brotli woff2 ufbx pugixml draco)
haniya_fetch_files(imath https://raw.githubusercontent.com/AcademySoftwareFoundation/Imath/5f27ba266d3ea1565e912570c30b5eafc89959f1
  src/Imath/half.h 270139a0a36405338104807f3f772bc8eecfe7ceaaec432162be053e7242b789
  src/Imath/ImathExport.h 5c2f253b5639f87e1156c355fb92f860b2f6bccefd25d6d36f432aec20b556f9
  src/Imath/ImathPlatform.h b116a009e02c9366fbdee28be81894ee1f14378533f304c7f20e095c2ceb1fd2
  src/Imath/ImathNamespace.h ea425dd299fe5610c41a922c88f902c9f119dfdf1158fb8cfd069e36bee7ff38
  config/ImathConfig.h.in 7c431fc5454720f905e3d5c078385ba358d1216bfa699203743c795fa50b9353
  LICENSE.md c20236d3b39fd20eba8e3d1fb3b892a5483df2e7d8d61bf43f165d3fac22f601)
haniya_fetch_files(basisu https://raw.githubusercontent.com/BinomialLLC/basis_universal/9bebe16726b3a61c8c213eeee3b7cffb462ef34e
  transcoder/basisu.h 2724dd59acbd332d43dde5f15a9b546ed851c45c7c2acbcdcab4a288c58628e0
  transcoder/basisu_astc_cfgs.inl 2f56d16cc37ddb6a5f361be42e3ab32ecbeefd94fd287d5bd46c15e0e1fdb34e
  transcoder/basisu_astc_hdr_core.h 4d1e2b68275c7f402623ab0824722d7e8d6e85adc2fc747a44c07e5321b366d4
  transcoder/basisu_astc_helpers.h f698c23506c0e59f3bd4cb645bd3b4d071b06f1112a0cf6a0de19a19cff837f8
  transcoder/basisu_containers.h 84a17dcb701dd22a44381ae226e3e9cdc9d361e74efc640d0ccb8bbbb081ee41
  transcoder/basisu_containers_impl.h 9810baeca8b39497101997cf309c0cee153f096af21f1eb8e12c142410f5ef2a
  transcoder/basisu_dds_transcoder.inl 18f731ebe27b311efda2a576b3bc76f1e1b541b25e9a790a9759f76effc61833
  transcoder/basisu_etc1_mods.inl ddf9efd40f07209c914f4051b94bbe1821915ae61b6ca39d61aafd0126c6dd0d
  transcoder/basisu_file_headers.h 5988f2d27e41a3f36ef5a2e350675dd30bd1ee2c70853e42a1d796a74d8178a9
  transcoder/basisu_idct.h 0b218ce8a9f72036c1e531387d2a168b950a2af2d5a40204f08a5ec381a2e4ee
  transcoder/basisu_transcoder.cpp 244cf0da60941c0311feed5e9c01b9225d6ca796292391d808a4fa3cf9e406f2
  transcoder/basisu_transcoder.h d60e4d56c7dbc392ec476e484cc5030046ecd378c554a5ffa898ccd0e1ec1b08
  transcoder/basisu_transcoder_internal.h 9e12e4543d2872c4c0beb91bf9438d5bed1205d52358fd15671b747d8485369f
  transcoder/basisu_transcoder_tables_astc.inc 7dd41c648d3ed8e7d511eb4af865669c4dd50b8ecead62a68fca471138c46e1a
  transcoder/basisu_transcoder_tables_astc_0_255.inc f41acb498be64349c48600e965664f4bec1161781169e3ec3411827c490ef4f8
  transcoder/basisu_transcoder_tables_atc_55.inc 4a510a20bffc3738d85d41e44633d44145931aa5734affb390c7836ec8b5dabb
  transcoder/basisu_transcoder_tables_atc_56.inc 94714b54f0c13c2f3ba5481fbfb40b974892048d59ab68419b369222f0a68075
  transcoder/basisu_transcoder_tables_bc7_m5_alpha.inc 4d713b839594f429d95f329d60f8ad495e932619111b5dfddffb688e3634b495
  transcoder/basisu_transcoder_tables_bc7_m5_color.inc e6f63d3ebce0ac84d801ec54614b6a4eeda3be3e994f3abbfc732377cfe5a531
  transcoder/basisu_transcoder_tables_dxt1_5.inc 500e640b5e6858fd10194eb4845670eb36d3ef9dc117a017632c1104ba3eb9d5
  transcoder/basisu_transcoder_tables_dxt1_6.inc 3d203465f9097845eddb821943d312bf8cffb04d8f5ce09c18d4c6df40519ed3
  transcoder/basisu_transcoder_tables_pvrtc2_45.inc 780711642098a91239ee37b3f9110469ee1c7da8dd9e440a43c7ba70f992ff9d
  transcoder/basisu_transcoder_tables_pvrtc2_alpha_33.inc 250d389235c0213757266441f72aee37cbe138a3c2a3f58b590ed53d6fb746fa
  transcoder/basisu_transcoder_uastc.h 8796f8e755b868c56967e3d4d53089c2aaac7e1f345b03be1e975016fcbaf11e
  transcoder/basisu_xbc7_decoder.h 7487d5c43fe2ff97aba5a3cee87cfcdcb433f003b72c47927d4d4aeebde7b2ea
  transcoder/basisu_xbc7_decoder.inl 485b6c4b9297047430ea8124319501d58389d96da38642f59dafd974d88d65d1
  zstd/zstd.h 9b4bc8245565c98ccfc61c07749928b57e7c0f6fddb0530c4f6aa1971893d88b
  zstd/zstd_errors.h 66a8c3f71d12ea6e797e4f622f31f3f8f81c41b36f48cad4f5de7d8bfb6aac0a
  LICENSE 065fcf48d6af21c0b75e23be5ed5753aee75c892e1c2cf178fa6736305614a5c)
haniya_fetch_files(bcdec https://raw.githubusercontent.com/iOrange/bcdec/80859ed3b7afb1c527a2a99d70c61457bea72d0c
  bcdec.h 134520764d96f70a27db814173616c89ad85db95fbd3328417c7a8c77e7ca189
  LICENSE 2414c782587f6e96661cb0d19d752432ddecfcc1a221b4cb12bc2253a54dc5ac)
haniya_fetch_files(etcdec https://raw.githubusercontent.com/iOrange/etcdec/972875d403ed8ac27e0f35c2f29d819e710a688a
  etcdec.h 57317112d44a1fc89d153fa4141587963a2ceeb22c597f23c594b301e1de6838
  LICENSE 2414c782587f6e96661cb0d19d752432ddecfcc1a221b4cb12bc2253a54dc5ac)
haniya_fetch_files(bc7enc https://raw.githubusercontent.com/richgel999/bc7enc_rdo/b9438627eef73a1157e84201b6fa6eb2ffd6d9f0
  bc7enc.cpp b90444a091530a13c61fa6375583fcc9bc9ca47e474fd71f818876de68c1b581
  bc7enc.h f40f4a956ed6a8845b7909e83831de09512424408b32ca29551bf49aee2fecf6
  rgbcx.cpp 059243ce8e8e3ec634bc1e3da3996115aaf36196a8d75a24d3dbb3c8bfe0ca98
  rgbcx.h 111bd4c0211eca172bec9d757e2e597a47c4e4731bb122c9e8761dca85711bba
  rgbcx_table4.h 5051cf4ce17cb1f9d011ef788b7c8d174f2270532da0514c9f394830bab72f36
  rgbcx_table4_small.h d484802656fb7f2249674263bbb14399ab9ccb2a997ac0030e51b17a4bf8595f
  LICENSE b3e843763e8d3bdeb0f469ecd4107fc32b5fa27ebee1af10d2066bc339292800)

function(haniya_foreign target)  # Warnings of code that is not ours.
  target_compile_options(${target} PRIVATE $<IF:$<CXX_COMPILER_ID:MSVC>,/W0,-w>)
  target_compile_features(${target} PRIVATE cxx_std_17)
  set_target_properties(${target} PROPERTIES POSITION_INDEPENDENT_CODE ON)
  if(NOT WIN32)
    target_link_libraries(${target} PRIVATE m)
  endif()
endfunction()

# WebP: the decoder alone, with its SIMD paths. The folder names files for every processor; each checks for its own.
file(GLOB webp_sources "${libwebp_SOURCE_DIR}/src/dec/*.c" "${libwebp_SOURCE_DIR}/src/demux/*.c" "${libwebp_SOURCE_DIR}/src/dsp/*.c" "${libwebp_SOURCE_DIR}/src/utils/*.c")
list(FILTER webp_sources EXCLUDE REGEX "/(enc|cost|lossless_enc|ssim)[^/]*[.]c$|(bit_writer|huffman_encode|quant_levels_utils|quant_enc)[^/]*[.]c$")
add_library(haniya_webp STATIC ${webp_sources})
target_include_directories(haniya_webp PRIVATE "${libwebp_SOURCE_DIR}")
target_include_directories(haniya_webp SYSTEM PUBLIC "${libwebp_SOURCE_DIR}/src")
if(NOT MSVC AND CMAKE_SYSTEM_PROCESSOR MATCHES "x86_64|AMD64|amd64")
  set_source_files_properties(${webp_sources} PROPERTIES COMPILE_OPTIONS "")
  foreach(source IN LISTS webp_sources)
    if(source MATCHES "_sse41[.]c$")
      set_source_files_properties("${source}" PROPERTIES COMPILE_OPTIONS "-msse4.1")
    elseif(source MATCHES "_avx2[.]c$")
      set_source_files_properties("${source}" PROPERTIES COMPILE_OPTIONS "-mavx2")
    endif()
  endforeach()
  target_compile_definitions(haniya_webp PRIVATE WEBP_HAVE_SSE2 WEBP_HAVE_SSE41 WEBP_HAVE_AVX2)
endif()
haniya_foreign(haniya_webp)

# Zstandard, as OpenEXR brings it along; KTX2 uses it too.
set(zstd "${openexr_SOURCE_DIR}/external/zstd/lib")
file(GLOB zstd_sources "${zstd}/common/*.c" "${zstd}/compress/*.c" "${zstd}/decompress/*.c")
add_library(haniya_zstd STATIC ${zstd_sources})
target_compile_definitions(haniya_zstd PRIVATE ZSTD_DISABLE_ASM)
target_include_directories(haniya_zstd SYSTEM PUBLIC "${zstd}")
haniya_foreign(haniya_zstd)

# OpenEXR: its C library with the deflate and JPEG 2000 coders that come with it. No Iex, IlmThread or C++ library.
set(IMATH_NAMESPACE_CUSTOM 0)
set(IMATH_INTERNAL_NAMESPACE Imath_3_2)
set(IMATH_NAMESPACE Imath)
set(Imath_VERSION_MAJOR 3)
set(Imath_VERSION_MINOR 2)
set(Imath_VERSION_PATCH 3)
set(IMATH_USE_NOEXCEPT ON)
set(OPENEXR_VERSION_MAJOR 3)
set(OPENEXR_VERSION_MINOR 5)
set(OPENEXR_VERSION_PATCH 5)
foreach(name zstd deflate openjph)
  foreach(part MAJOR MINOR PATCH)
    set(${name}_VERSION_${part} 0)
  endforeach()
endforeach()
set(OPENEXR_LIB_SOVERSION 0)
set(Imath_SOVERSION 0)
set(OPENEXR_NAMESPACE_CUSTOM 0)
set(OPENEXR_INTERNAL_IMF_NAMESPACE Imf_3_5)
set(OPENEXR_IMF_NAMESPACE Imf)
set(exr_generated "${PROJECT_BINARY_DIR}/generated/openexr")
configure_file("${imath_SOURCE_DIR}/config/ImathConfig.h.in" "${exr_generated}/Imath/ImathConfig.h")
configure_file("${imath_SOURCE_DIR}/config/ImathConfig.h.in" "${exr_generated}/ImathConfig.h")
configure_file("${openexr_SOURCE_DIR}/cmake/OpenEXRConfig.h.in" "${exr_generated}/OpenEXRConfig.h")
configure_file("${openexr_SOURCE_DIR}/cmake/OpenEXRConfigInternal.h.in" "${exr_generated}/OpenEXRConfigInternal.h")
set(ILMTHREAD_THREADING_ENABLED ON)
set(ILMTHREAD_NAMESPACE_CUSTOM 0)
set(ILMTHREAD_INTERNAL_NAMESPACE IlmThread_3_5)
set(ILMTHREAD_NAMESPACE IlmThread)
configure_file("${openexr_SOURCE_DIR}/cmake/IlmThreadConfig.h.in" "${exr_generated}/IlmThreadConfig.h")
file(GLOB exr_sources "${openexr_SOURCE_DIR}/src/lib/OpenEXRCore/*.c" "${openexr_SOURCE_DIR}/src/lib/OpenEXRCore/*.cpp"
  "${openexr_SOURCE_DIR}/external/deflate/lib/*.c" "${openexr_SOURCE_DIR}/external/deflate/lib/x86/*.c" "${openexr_SOURCE_DIR}/external/deflate/lib/arm/*.c")
file(GLOB_RECURSE jph_sources "${openexr_SOURCE_DIR}/external/OpenJPH/src/core/*.cpp" "${openexr_SOURCE_DIR}/external/OpenJPH/src/core/*.c")
list(FILTER jph_sources EXCLUDE REGEX "_(sse|sse2|ssse3|avx|avx2|avx512|vsx|wasm)[.]cpp$")
add_library(haniya_exr STATIC ${exr_sources} ${jph_sources})
target_compile_definitions(haniya_exr PRIVATE _FILE_OFFSET_BITS=64 OJPH_DISABLE_SIMD)
target_include_directories(haniya_exr PRIVATE "${openexr_SOURCE_DIR}/external/deflate" "${openexr_SOURCE_DIR}/external/OpenJPH/src/core" "${openexr_SOURCE_DIR}/external/OpenJPH/src/core/openjph")
target_include_directories(haniya_exr SYSTEM PUBLIC "${exr_generated}" "${openexr_SOURCE_DIR}/src/lib/OpenEXRCore" "${imath_SOURCE_DIR}/src/Imath")
target_link_libraries(haniya_exr PRIVATE haniya_zstd)
haniya_foreign(haniya_exr)

# SVG. It looks for no fonts of the system, which would make the same file look different elsewhere.
# Pictures that a drawing names are read by the engine, below the project's folder, instead of from anywhere.
file(READ "${lunasvg_SOURCE_DIR}/source/svgelement.cpp" svg_element)
set(svg_reads "return plutovg_surface_load_from_image_file(href.data());")
string(FIND "${svg_element}" "${svg_reads}" at)
if(at EQUAL -1)
  message(FATAL_ERROR "Review how lunasvg reads the pictures a drawing names")
endif()
string(REPLACE "${svg_reads}" "return haniyaSvgPicture(href);" svg_element "${svg_element}")
file(CONFIGURE OUTPUT "${PROJECT_BINARY_DIR}/generated/svgelement.cpp"
  CONTENT "#include <plutovg.h>\n#include <string>\nplutovg_surface_t* haniyaSvgPicture(const std::string& href);\n@svg_element@" @ONLY)
file(GLOB svg_sources "${lunasvg_SOURCE_DIR}/source/*.cpp" "${lunasvg_SOURCE_DIR}/plutovg/source/*.c")
list(FILTER svg_sources EXCLUDE REGEX "/svgelement[.]cpp$")
list(APPEND svg_sources "${PROJECT_BINARY_DIR}/generated/svgelement.cpp")
add_library(haniya_svg STATIC ${svg_sources})
target_compile_definitions(haniya_svg PUBLIC LUNASVG_BUILD_STATIC PLUTOVG_BUILD_STATIC PRIVATE LUNASVG_BUILD PLUTOVG_BUILD LUNASVG_DISABLE_LOAD_SYSTEM_FONTS PLUTOVG_DISABLE_FONT_FACE_CACHE_LOAD)
target_include_directories(haniya_svg PRIVATE "${lunasvg_SOURCE_DIR}/source")
target_include_directories(haniya_svg SYSTEM PUBLIC "${lunasvg_SOURCE_DIR}/include" "${lunasvg_SOURCE_DIR}/plutovg/include")
haniya_foreign(haniya_svg)

# Basis Universal: the transcoder, which also reads ASTC blocks of every size.
add_library(haniya_basisu STATIC "${basisu_SOURCE_DIR}/transcoder/basisu_transcoder.cpp")
target_compile_definitions(haniya_basisu PUBLIC BASISD_SUPPORT_KTX2_ZSTD=1 BASISD_SUPPORT_PVRTC1=0 BASISD_SUPPORT_PVRTC2=0 BASISD_SUPPORT_ATC=0 BASISD_SUPPORT_FXT1=0)
target_include_directories(haniya_basisu SYSTEM PUBLIC "${basisu_SOURCE_DIR}/transcoder")
target_link_libraries(haniya_basisu PRIVATE haniya_zstd)
haniya_foreign(haniya_basisu)

# Block compression: bcdec and etcdec read, bc7enc and rgbcx write.
add_library(haniya_blocks STATIC Engine/Formats/BlockCodecs.c "${bc7enc_SOURCE_DIR}/bc7enc.cpp" "${bc7enc_SOURCE_DIR}/rgbcx.cpp")
target_compile_definitions(haniya_blocks PUBLIC BCDEC_BC4BC5_PRECISE)
target_include_directories(haniya_blocks SYSTEM PUBLIC "${bcdec_SOURCE_DIR}" "${etcdec_SOURCE_DIR}" "${bc7enc_SOURCE_DIR}")
haniya_foreign(haniya_blocks)

# WOFF and WOFF2.
file(GLOB brotli_sources "${brotli_SOURCE_DIR}/c/common/*.c" "${brotli_SOURCE_DIR}/c/dec/*.c")
add_library(haniya_woff2 STATIC ${brotli_sources} "${woff2_SOURCE_DIR}/src/table_tags.cc" "${woff2_SOURCE_DIR}/src/variable_length.cc"
  "${woff2_SOURCE_DIR}/src/woff2_common.cc" "${woff2_SOURCE_DIR}/src/woff2_dec.cc" "${woff2_SOURCE_DIR}/src/woff2_out.cc")
target_include_directories(haniya_woff2 PRIVATE "${brotli_SOURCE_DIR}/c/include")
target_include_directories(haniya_woff2 SYSTEM PUBLIC "${woff2_SOURCE_DIR}/include")
haniya_foreign(haniya_woff2)
file(GLOB deflate_sources "${openexr_SOURCE_DIR}/external/deflate/lib/*.c" "${openexr_SOURCE_DIR}/external/deflate/lib/x86/*.c" "${openexr_SOURCE_DIR}/external/deflate/lib/arm/*.c")
add_library(haniya_deflate STATIC ${deflate_sources})
target_include_directories(haniya_deflate SYSTEM PUBLIC "${openexr_SOURCE_DIR}/external/deflate")
haniya_foreign(haniya_deflate)

# FBX.
add_library(haniya_ufbx STATIC "${ufbx_SOURCE_DIR}/ufbx.c")
target_include_directories(haniya_ufbx SYSTEM PUBLIC "${ufbx_SOURCE_DIR}")
target_compile_definitions(haniya_ufbx PUBLIC UFBX_REAL_IS_FLOAT=0)
haniya_foreign(haniya_ufbx)

# XML, for COLLADA.
add_library(haniya_pugixml STATIC "${pugixml_SOURCE_DIR}/src/pugixml.cpp")
target_include_directories(haniya_pugixml SYSTEM PUBLIC "${pugixml_SOURCE_DIR}/src")
haniya_foreign(haniya_pugixml)

# Draco: what reads meshes, with every way of packing them that its encoder has had.
file(GLOB_RECURSE draco_sources "${draco_SOURCE_DIR}/src/draco/attributes/*.cc" "${draco_SOURCE_DIR}/src/draco/compression/*.cc" "${draco_SOURCE_DIR}/src/draco/core/*.cc"
  "${draco_SOURCE_DIR}/src/draco/mesh/*.cc" "${draco_SOURCE_DIR}/src/draco/metadata/*.cc" "${draco_SOURCE_DIR}/src/draco/point_cloud/*.cc")
list(FILTER draco_sources EXCLUDE REGEX "(encod[^/]*|_test[^/]*|expert_encode)[.]cc$")
file(CONFIGURE OUTPUT "${PROJECT_BINARY_DIR}/generated/draco/draco/draco_features.h" CONTENT "#pragma once
#define DRACO_MESH_COMPRESSION_SUPPORTED
#define DRACO_NORMAL_ENCODING_SUPPORTED
#define DRACO_STANDARD_EDGEBREAKER_SUPPORTED
#define DRACO_PREDICTIVE_EDGEBREAKER_SUPPORTED
#define DRACO_BACKWARDS_COMPATIBILITY_SUPPORTED
")
add_library(haniya_draco STATIC ${draco_sources})
target_include_directories(haniya_draco SYSTEM PUBLIC "${draco_SOURCE_DIR}/src" "${PROJECT_BINARY_DIR}/generated/draco")
haniya_foreign(haniya_draco)

# Every format module is a library of its own in "formats" beside the programs.
add_custom_target(haniya_formats)
get_property(multi_config GLOBAL PROPERTY GENERATOR_IS_MULTI_CONFIG)
set(formats_folder "${PROJECT_BINARY_DIR}/formats")
if(multi_config)
  set(formats_folder "${PROJECT_BINARY_DIR}/$<CONFIG>/formats")
endif()
function(haniya_format_module name)
  cmake_parse_arguments(arg "" "" "SOURCES;LIBRARIES;NOTICES" ${ARGN})
  add_library(haniya_format_${name} MODULE Engine/Formats/Module.cpp ${arg_SOURCES})
  target_link_libraries(haniya_format_${name} PRIVATE haniya_import ${arg_LIBRARIES})
  target_compile_options(haniya_format_${name} PRIVATE $<IF:$<CXX_COMPILER_ID:MSVC>,/W4;/permissive-;/utf-8,-Wall;-Wextra;-Wpedantic>)
  set_target_properties(haniya_format_${name} PROPERTIES PREFIX "" OUTPUT_NAME ${name} CXX_VISIBILITY_PRESET hidden VISIBILITY_INLINES_HIDDEN ON
    LIBRARY_OUTPUT_DIRECTORY "${formats_folder}")
  if(NOT WIN32)
    target_link_options(haniya_format_${name} PRIVATE -Wl,--exclude-libs,ALL -Wl,--gc-sections -s)
  endif()
  add_dependencies(haniya_formats haniya_format_${name})
  # Its licenses go wherever it goes.
  set(text)
  foreach(notice IN LISTS arg_NOTICES)
    file(READ "${notice}" part)
    get_filename_component(folder "${notice}" DIRECTORY)
    string(REGEX REPLACE "^.*/_deps/([^/]*)-src" "\\1" folder "${folder}")
    string(APPEND text "==== ${folder} ====\n\n${part}\n\n")
  endforeach()
  if(NOT arg_NOTICES)
    file(READ "${PROJECT_SOURCE_DIR}/LICENSE" text)
  endif()
  file(CONFIGURE OUTPUT "${PROJECT_BINARY_DIR}/generated/formats/${name}.txt" CONTENT "@text@" @ONLY)
  add_custom_command(TARGET haniya_format_${name} POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_if_different "${PROJECT_BINARY_DIR}/generated/formats/${name}.txt" "${formats_folder}/${name}.txt" VERBATIM)
  foreach(component Tools Editor Kit)
    install(TARGETS haniya_format_${name} LIBRARY DESTINATION formats COMPONENT ${component})
    install(FILES "${PROJECT_BINARY_DIR}/generated/formats/${name}.txt" DESTINATION formats COMPONENT ${component})
  endforeach()
endfunction()
haniya_format_module(webp SOURCES Engine/Formats/Webp.cpp LIBRARIES haniya_webp NOTICES "${libwebp_SOURCE_DIR}/COPYING")
haniya_format_module(svg SOURCES Engine/Formats/Svg.cpp LIBRARIES haniya_svg
  NOTICES "${lunasvg_SOURCE_DIR}/LICENSE" "${lunasvg_SOURCE_DIR}/plutovg/LICENSE" "${lunasvg_SOURCE_DIR}/plutovg/source/FTL.TXT")
haniya_format_module(exr SOURCES Engine/Formats/Exr.cpp LIBRARIES haniya_exr
  NOTICES "${openexr_SOURCE_DIR}/LICENSE.md" "${imath_SOURCE_DIR}/LICENSE.md" "${openexr_SOURCE_DIR}/external/deflate/COPYING"
    "${openexr_SOURCE_DIR}/external/OpenJPH/LICENSE" "${openexr_SOURCE_DIR}/external/zstd/LICENSE")
haniya_format_module(psd SOURCES Engine/Formats/Psd.cpp)
haniya_format_module(fbx SOURCES Engine/Formats/Fbx.cpp Engine/Formats/FbxMesh.cpp Engine/Formats/FbxRig.cpp Engine/Formats/FbxMaterial.cpp Engine/Formats/ModelParts.cpp LIBRARIES haniya_ufbx
  NOTICES "${ufbx_SOURCE_DIR}/LICENSE")
haniya_format_module(dae SOURCES Engine/Formats/Dae.cpp Engine/Formats/DaeFile.cpp Engine/Formats/DaeMesh.cpp Engine/Formats/DaeRig.cpp Engine/Formats/DaeMaterial.cpp Engine/Formats/ModelParts.cpp
  LIBRARIES haniya_pugixml NOTICES "${pugixml_SOURCE_DIR}/LICENSE.md")
haniya_format_module(draco SOURCES Engine/Formats/Draco.cpp LIBRARIES haniya_draco NOTICES "${draco_SOURCE_DIR}/LICENSE")
haniya_format_module(fonts SOURCES Engine/Formats/Fonts.cpp Engine/Formats/BitmapFont.cpp Engine/Import/OutlineFont.cpp LIBRARIES haniya_woff2 haniya_deflate
  NOTICES "${woff2_SOURCE_DIR}/LICENSE" "${brotli_SOURCE_DIR}/LICENSE" "${openexr_SOURCE_DIR}/external/deflate/COPYING")
haniya_format_module(textures SOURCES Engine/Formats/Dds.cpp Engine/Formats/Ktx.cpp Engine/Formats/Blocks.cpp Engine/Formats/Container.cpp
  LIBRARIES haniya_blocks haniya_basisu haniya_zstd
  NOTICES "${bcdec_SOURCE_DIR}/LICENSE" "${etcdec_SOURCE_DIR}/LICENSE" "${bc7enc_SOURCE_DIR}/LICENSE" "${basisu_SOURCE_DIR}/LICENSE" "${openexr_SOURCE_DIR}/external/zstd/LICENSE")
