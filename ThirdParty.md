# Native dependencies

HaniyaEngine's own MIT license does not replace these upstream terms. The build
fetches unmodified archives pinned by SHA-256 in CMakeLists.txt.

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
* [raylib 5.5](https://github.com/raysan5/raylib/tree/5.5):
  zlib/libpng, Ramon Santamaria and contributors. Desktop windowing, input,
  OpenGL, image loading and audio. Its bundled GLFW is zlib/libpng licensed.
* [cgltf bundled with raylib 5.5](https://github.com/raysan5/raylib/blob/5.5/src/external/cgltf.h):
  MIT, Johannes Kuhlmann and contributors, with MIT JSON parser by Serge A.
  Zaitsev. The static GLB and glTF importer uses the implementation built into raylib.
* [raylib bundled components](https://github.com/raysan5/raylib/tree/5.5/src/external):
  the Game component includes upstream copyright and license excerpts in
  `raylib-external.txt`, including optional codecs not required by every scene.
  For dual-licensed public-domain/MIT components use the MIT option.

The platform supplies its system libraries and graphics driver. CMake,
the C++ toolchain and Python are build/test tools, not game dependencies.
When updating raylib, review the bundled sources, terms and notice ranges
again before changing the pinned hash.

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
