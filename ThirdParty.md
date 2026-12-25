# Native dependencies

HaniyaEngine's own MIT license does not replace these upstream terms. The build
fetches archives pinned by SHA-256 in CMakeLists.txt and cmake/*.cmake.

* [acorn 8.15.0](https://github.com/acornjs/acorn/tree/8.15.0):
  MIT, Copyright (C) 2012-2022 by various contributors. Reads the statements of
  transpiled modules for `haniya build`. The npm archive is pinned by SHA-256 in
  `cmake/Cook.cmake`; its `dist/acorn.js` is embedded in the development tools and
  never in a player. Tools installations include `licenses/acorn.txt`.

* [TypeScript 7.1.2](https://github.com/microsoft/TypeScript):
  Apache-2.0, Microsoft Corporation; its notices are in
  `licenses/typescript-notice.txt`. The native compiler checks the types of
  scripts. [esbuild 0.25.0](https://github.com/evanw/esbuild/tree/v0.25.0): MIT,
  Evan Wallace. Writes the JavaScript of games and bundles npm packages. Both are
  programs of their own beside `haniya`, in `typescript/`; the npm archives are
  pinned by SHA-256 in `cmake/ScriptTools.cmake`. Never in a game.

* [miniz 3.1.0](https://github.com/richgel999/miniz/tree/3.1.0):
  MIT, Rich Geldreich, RAD Game Tools and Valve Software. Writes and reads the ZIP
  files of finished games in the development tools (`cmake/Zip.cmake`). Never in
  a player. Tools installations include `licenses/miniz.txt`.

* [earcut.hpp 2.2.4](https://github.com/mapbox/earcut.hpp/tree/v2.2.4):
  ISC, Mapbox. CPU triangulation of validated contours in the content graph.
  Tools, Editor, Player and Game installations include `licenses/earcut.txt`.

* [curl 8.24.0](https://github.com/curl/curl/releases/tag/curl-8_24_0):
  the curl license (MIT style), Daniel Stenberg and contributors. libcurl alone, linked
  statically: HTTP, HTTPS and WebSocket for `ctx.net`; all other protocols are left out. On
  Windows the system's own Schannel encrypts. Pinned by SHA-256 in `cmake/Net.cmake`.
  Tools, Editor, Player and Game installations include `licenses/curl.txt`.
* [Mbed TLS 3.6.8](https://github.com/Mbed-TLS/mbedtls/releases/tag/mbedtls-3.6.8):
  Apache-2.0 (chosen from Apache-2.0 OR GPL-2.0-or-later), The Mbed TLS Contributors. The
  encryption of libcurl outside Windows, with the certificates of the system. Not built on
  Windows. The archive is checked against the SHA-256 that its release publishes.
  Installations for other systems than Windows include `licenses/mbedtls.txt`.
* [ENet 2.7.3](https://github.com/zpl-c/enet/tree/v2.7.3), the zpl-c fork with IPv6:
  MIT, Lee Salzman, Vladyslav Hrytsenko and Dominik Madarasz. One header, for reliable and
  unreliable messages over UDP. Pinned by SHA-256 in `cmake/Net.cmake`, which changes one condition: packets
  with `ENET_PACKET_FLAG_UNTHROTTLED` are not thrown away when the network gets slower.
  Tools, Editor, Player and Game installations include `licenses/enet.txt`.
* [meshoptimizer 1.3](https://github.com/zeux/meshoptimizer/tree/v1.3):
  MIT, Copyright (c) 2016-2026 Arseny Kapoulkine. Levels of detail of static models and the order of their
  triangles, and compressed meshes in glTF; only its simplifier, vertex cache optimizer and decoders are compiled. Pinned by SHA-256 in
  `cmake/Meshes.cmake`. Tools, Editor, Player and Game installations include `licenses/meshoptimizer.txt`.
* [Jolt Physics 5.7.0](https://github.com/jrouwe/JoltPhysics/tree/v5.7.0): MIT, Jorrit Rouwe. The library of the optional
  package `@haniya/physics-jolt`, with [V-HACD 4.1](https://github.com/kmammou/v-hacd/tree/22ec20a7f8ea221ab600df869369b9c6a258cb10):
  BSD-3-Clause, Khaled Mamou, which splits hollow models into convex parts while a game is built.
* [Box2D 3.2.0](https://github.com/erincatto/box2d/tree/v3.2.0): MIT, Erin Catto. The library of the optional package
  `@haniya/physics-box2d`. Compilers older than Visual Studio 17.9 get another form of its `B2_SWAP`.

* [Recast Navigation 1.6.0](https://github.com/recastnavigation/recastnavigation/tree/v1.6.0): zlib, Mikko Mononen. The library
  of the optional package `@haniya/navigation-recast`. Its `DetourMath.h` is replaced by one whose sines are the same on every
  computer, and `dtNodeIndex` has 32 bits.

* [Noto Color Emoji 2.051](https://github.com/googlefonts/noto-emoji/tree/v2.051): SIL OFL 1.1, Google LLC. The font that the optional
  package `@haniya/text-extended` brings, unmodified, for games that call `text.emoji()`.

* The optional package `@haniya/audio-streaming` holds dr_libs, libogg, libvorbis and libopus, which are listed below.

  Jolt, V-HACD, Box2D, Recast and Noto Color Emoji are pinned by SHA-256 in `cmake/Packages.cmake`. Their notices are in `packages/<name>/licenses` of the Tools
  installation, and in `licenses/packages` of games that use the package; other games contain nothing of them.

## Format libraries

Each library in `formats` beside the programs reads some of the less common files. It is loaded when such a file is
used, is part of the Tools and Editor installations, and comes with a release only when the game reads such files while
it runs (or asks for it with `build.formats`). `formats/<name>.txt` holds the licenses of all that is in it. All
archives are pinned by SHA-256 in `cmake/Formats.cmake`.

* `webp`: [libwebp 1.6.0](https://github.com/webmproject/libwebp/tree/v1.6.0), BSD-3-Clause, Google Inc. The decoder
  and the reader of animations only.
* `svg`: [lunasvg 3.5.0](https://github.com/sammycage/lunasvg/tree/v3.5.0) with plutovg, MIT, Samuel Ugochukwu. Its
  rasterizer comes from FreeType (FreeType License). One line is changed in the build tree: pictures that a drawing names
  are read through the engine, which stays in the project's folder.
* `exr`: [OpenEXR 3.5.5](https://github.com/AcademySoftwareFoundation/openexr/tree/v3.5.5) (its C core), BSD-3-Clause,
  Contributors to the OpenEXR Project, and one header of [Imath 3.2.3](https://github.com/AcademySoftwareFoundation/Imath),
  BSD-3-Clause. The archive brings libdeflate (MIT, Eric Biggers and others), OpenJPH (BSD-2-Clause, Aous Naman and
  others) and zstd (BSD-3-Clause, chosen from BSD OR GPL-2.0, Meta Platforms).
* `fbx`: [ufbx 0.25.0](https://github.com/ufbx/ufbx/tree/v0.25.0), MIT (chosen from MIT OR Unlicense), Samuli Raivio.
* `draco` (compressed meshes in glTF): [Draco 1.5.9](https://github.com/google/draco/tree/1.5.9), Apache-2.0, The Draco Authors.
  The decoder only.
* `dae` (COLLADA): [pugixml 1.16](https://github.com/zeux/pugixml/tree/v1.16), MIT, Arseny Kapoulkine.
* `fonts` (WOFF, WOFF2, BMFont): [woff2 1.0.3](https://github.com/google/woff2/tree/v1.0.3) and
  [Brotli 1.2.1](https://github.com/google/brotli/tree/v1.2.1), MIT, Google Inc. and the Brotli Authors, for reading only;
  and libdeflate as above.
* `psd`: no code of others.
* `textures` (DDS, KTX, KTX2 and block compression): the transcoder of
  [Basis Universal 2.5](https://github.com/BinomialLLC/basis_universal), Apache-2.0, Binomial LLC;
  [bcdec](https://github.com/iOrange/bcdec) and [etcdec](https://github.com/iOrange/etcdec), MIT, Sergii Kudlai;
  [bc7enc_rdo](https://github.com/richgel999/bc7enc_rdo), MIT, Richard Geldreich Jr., of which only the encoders without
  rate distortion optimization are used; and zstd as above.

## Everything else

* [nlohmann/json 3.12.0](https://github.com/nlohmann/json/tree/v3.12.0):
  MIT, Niels Lohmann and contributors. Scene and command serialization.
* [Dear ImGui 1.91.9b docking](https://github.com/ocornut/imgui/tree/v1.91.9b-docking):
  MIT, Copyright (c) 2014-2025 Omar Cornut. Only the editor uses the UI and
  its OpenGL renderer. `licenses/imgui.txt` accompanies the Editor installation;
  neither the UI nor the window mark is linked into the game player. System
  fonts are loaded locally and not bundled or redistributed.
* [Lua 5.4.8](https://www.lua.org/ftp/lua-5.4.8.tar.gz):
  MIT, Copyright (C) 1994-2025 Lua.org, PUC-Rio. The VM, auxiliary API and
  math module are linked statically. The original copyright and license are
  included at the end of `licenses/lua.txt` in each game installation.
* [QuickJS-ng 0.18.0](https://github.com/quickjs-ng/quickjs/tree/v0.18.0):
  MIT, Copyright (c) 2017-2026 Fabrice Bellard, Charlie Gordon, Ben Noordhuis,
  and Saúl Ibarra Corretgé. Only the four core C files (`dtoa.c`, `libregexp.c`,
  `libunicode.c`, `quickjs.c`; no `quickjs-libc.c`) are built, pinned by SHA-256
  in `cmake/Script.cmake` and linked statically into `haniya_script`.
  `cmake/QuickJs.cmake` changes the copy of `quickjs.c` in the build tree: faster
  lookups in `Map`, and entry points for compiled scripts. The C code that
  `haniya build --out` writes includes its `quickjs.h`.
  Installations include `licenses/quickjs-ng.txt`.
* [raylib 5.5](https://github.com/raysan5/raylib/tree/5.5):
  zlib/libpng, Ramon Santamaria and contributors. Desktop windowing, input,
  OpenGL, image loading and audio. Its bundled GLFW is zlib/libpng licensed.
  The compatibility build adapts build-tree copies of raudio, rmodels and
  rtextures to avoid compiling a second copy of the shared decoders.
* [glad 0.1.36](https://github.com/Dav1dde/glad/tree/v0.1.36):
  MIT and Khronos notices, pinned by SHA-256 in `cmake/GlCompat.cmake`.
  The explicit SDL compatibility player generates a GL 3.3 core loader from
  glad's packaged registry and installs its original license as `glad.txt`.
* [cgltf 1.15](https://github.com/jkuhlmann/cgltf/tree/v1.15): MIT, Johannes
  Kuhlmann and contributors, including the MIT JSON parser by Serge A. Zaitsev.
* [stb](https://github.com/nothings/stb/tree/f0569113c93ad095470c54bf34a17b36646bbbb5):
  stb_image and stb_image_write, MIT option, Sean Barrett and contributors.
* [stb_vorbis 1.25](https://github.com/nothings/stb/blob/142a31d651b375e93e1c43db82b1c9b49d59c126/stb_vorbis.c):
  MIT option, Sean Barrett and contributors. One unmodified file from a later stb commit (2026-12-07, `dev` branch),
  pinned by its own SHA-256, because the pinned stb archive still holds 1.22, whose header parser
  writes out of bounds and frees uninitialised pointers. Covered by the installed stb license. Only the v1 mixer uses it.
* [Wuffs 0.4.0-alpha.13](https://github.com/google/wuffs-mirror-release-c/tree/04a296e3ba98e00bcf0476f23a996e409eddc5c6):
  Apache-2.0 or MIT, The Wuffs Authors. Reads PNG, BMP, TGA and GIF for v2, and JPEG beyond 2 GiB. One generated C file
  pinned by SHA-256 in `cmake/Decoders.cmake`, of which `Engine/Import/Wuffs.c` names the parts that are compiled.
  Installations include `licenses/wuffs.txt`.
* [libvorbis 1.3.7](https://github.com/xiph/vorbis/tree/v1.3.7) and
  [libogg 1.3.6](https://github.com/xiph/ogg/tree/v1.3.6): BSD-3-Clause, Xiph.Org Foundation. They read the
  Vorbis sounds of v2: the decoder without the encoder settings and the file reader, and of libogg only
  `bitwise.c`. Pinned by SHA-256 in `cmake/Decoders.cmake`; installations include `licenses/vorbis.txt` and
  `licenses/ogg.txt`.
* [libopus 1.6.1](https://github.com/xiph/opus/tree/v1.6.1): BSD-3-Clause, Xiph.Org Foundation, Skype Limited and others; its patent
  licences are free of charge. It reads Opus sounds of v2, built from its lists of files without the parts for single
  processors and without neural networks. Pinned by SHA-256 in `cmake/Decoders.cmake`; installations include `licenses/opus.txt`.
* [dr_libs](https://github.com/mackron/dr_libs/tree/dfbebc36e7a17a0f9511798c1bd77d96f0e74413):
  dr_mp3, dr_flac and dr_wav, MIT-0 option, David Reid and contributors.
  These independent CPU decoders are pinned in `cmake/Decoders.cmake`.
  They are linked into the Vulkan player as well since M2-E, whose packages carry
  the same notices. Their licenses are installed individually with Tools and appended to the
  existing v1 desktop notice file for compatibility with older ZIP readers.
* [raylib bundled components](https://github.com/raysan5/raylib/tree/5.5/src/external):
  the Game component includes upstream copyright and license excerpts in
  `raylib-external.txt`, including optional codecs not required by every scene.
  For dual-licensed public-domain/MIT components use the MIT option.

Vulkan renderer foundation (D-003, `cmake/Vulkan.cmake`, pinned by SHA-256 there):

* [SDL 3.4.22](https://github.com/libsdl-org/SDL/tree/release-3.4.22):
  zlib, Sam Lantinga and contributors. Windows, input and Vulkan surfaces;
  built static with its OpenGL, renderer, GPU, camera and audio parts off.
* [volk (vulkan-sdk-1.4.370.0)](https://github.com/zeux/volk):
  MIT, Arseny Kapoulkine. Vulkan function loading, compiled into `haniya_gpu`.
* [Vulkan Memory Allocator 3.5.0](https://github.com/GPUOpen-LibrariesAndSDKs/VulkanMemoryAllocator/tree/v3.5.0):
  MIT, Advanced Micro Devices. GPU memory sub-allocation.
* [Vulkan-Headers (vulkan-sdk-1.4.370.0)](https://github.com/KhronosGroup/Vulkan-Headers):
  Apache-2.0 or MIT, The Khronos Group. Headers only.
* [Slang 2026.24.1](https://github.com/shader-slang/slang/releases/tag/v2026.24.1):
  Apache-2.0 with LLVM exception, Slang project contributors. The shader
  compiler library is used by development builds, tools and the editor; its
  DLLs are copied next to the programs that need them. Game players load
  precompiled SPIR-V and do not ship Slang.
* [Tracy 0.15.0](https://github.com/wolfpld/tracy/tree/v0.15.0), only with
  `HANIYA_PROFILE=ON`: BSD-3-Clause, Bartosz Taudul. Never in release players.
* [NVRHI (648f745)](https://github.com/NVIDIAGameWorks/nvrhi), only with
  `HANIYA_RHI_TRIAL=ON`: MIT, NVIDIA. A comparison program, not part of the engine.

The platform supplies its system libraries and graphics driver. CMake,
the C++ toolchain and Python are build/test tools, not game dependencies.
When updating raylib, review the bundled sources, terms and notice ranges
again before changing the pinned hash.

## Text

Pinned by SHA-256 in `cmake/Text.cmake` for the Vulkan build. The Editor
component installs the two unmodified fonts and the following notices.

* FreeType 2.15.0, The FreeType Project, under the FreeType License
  (`licenses/freetype.txt`). Glyph outlines and distance fields.
* HarfBuzz 15.2.0, Old MIT (`licenses/harfbuzz.txt`). Text shaping, and painting glyphs with colours (`harfbuzz-raster`).
* [SheenBidi 3.1.0](https://github.com/Tehreer/SheenBidi/tree/v3.1.0), Apache-2.0, Muhammad Tayyab Akram (`licenses/sheenbidi.txt`,
  with its NOTICE). The order of text that is read from the right, and scripts.
* [libunibreak 8.0.1](https://github.com/adah1972/libunibreak/tree/libunibreak_8_0_1), zlib, Wu Yongwei, Tom Hacohen and others
  (`licenses/libunibreak.txt`). Where lines may break, and what is one letter.
* Noto Sans Regular (notofonts.github.io revision
  0e03236297f1d4827976821753e93efc2bce365a) and Noto Sans SC Regular
  (noto-cjk Sans2.004), SIL OFL 1.1 (`licenses/Noto-OFL.txt`).
  Copyright lines come from each font's name table.

## Review and packaging

The image and audio paths also use bundled components such as stb_image,
stb_vorbis, dr_mp3 and dr_flac. In the source tree, `Tools/Notices.py` extracts
notices from pinned sources. Check its ranges against each updated source.
`CMakeLists.txt` installs notices for Game and Editor.
`Tools/Export.py` checks the expected license files in game ZIPs.

Before reusing a standalone library or a module from another project such
as Godot, record the upstream revision, files, authors, local changes,
transitive dependencies and distribution scope. Review embedded components
individually and retain required notices in source and shipped packages.
Record the provenance and redistribution permissions of sample assets too.
Godot is an evaluation candidate only. This revision adds no dependency.

The models and sounds of `Samples/Games/StylizedBay` are original work of this project under its MIT license. The
scripts that make them, `Art/make_props.py` (Blender) and `Art/make_sounds.py`, are kept next to them.
