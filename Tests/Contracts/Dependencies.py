"""Guard A02 leaf targets. Do not confuse build order with link dependencies."""
from pathlib import Path
import re

root = Path(__file__).resolve().parents[2]
base = root/"Engine/Base"
world = root/"Engine/World"
systems = root/"Engine/Systems"
gameapi = root/"Engine/GameAPI"
script = root/"Engine/Script"
extensions = root/"Engine/Extensions"
runtime = root/"Engine/Runtime"
cook = root/"Engine/Cook"
network = root/"Engine/Net"
operations = root/"Engine/Operations"
render = root/"Engine/Render"
assets = root/"Engine/Assets"
content = root/"Engine/Content"
importers = root/"Engine/Import"
formats = root/"Engine/Formats"
platform = root/"Engine/Platform"
gpu = root/"Engine/Gpu"
native = root/"Engine/Native"
renderer = root/"Engine/Renderer"
text = root/"Engine/Text"
# target -> (module directory, public include directory, allowed link targets, readable public headers)
modules = {
    "haniya_content": ("Content", content, content/"include", {"haniya_render", "haniya_schema", "haniya_meshopt"},
                       [content/"include", render/"include", world/"include", base/"include",
                        root/"Engine/Schema/include"]),  # The fields of scene files.
    "haniya_import": ("Import", importers, importers/"include", {"haniya_assets", "haniya_content", "haniya_codecs", "haniya_vorbis", "haniya_opus", "haniya_wuffs", "haniya_meshopt", "nlohmann_json::nlohmann_json", "${CMAKE_DL_LIBS}"},
                      [importers/"include", assets/"include", content/"include", render/"include", world/"include", base/"include"]),
    # M3-G: one library for each of the less common formats. Tools and players load them when a file needs them, and nothing links them.
    "haniya_format_*": ("Formats", formats, formats/"include", set(), [importers, importers/"include", assets/"include", content/"include", render/"include", world/"include", base/"include"]),
    "haniya_base": ("Base", base, base/"include", {"Threads::Threads"}, [base/"include"]),
    "haniya_world": ("World", world, world/"include", {"haniya_base"}, [world/"include", base/"include"]),
    "haniya_systems": ("Systems", systems, systems/"include", {"haniya_world"},
                       [systems/"include", world/"include", base/"include"]),
    "haniya_render": ("Render", render, render/"include", {"haniya_world"},
                      [render/"include", world/"include", base/"include"]),
    "haniya_assets": ("Assets", assets, assets/"include", {"haniya_base"}, [assets/"include", base/"include"]),
    # D-003: the platform layer and the RHI. Neither sees the world, scripts or the old renderer.
    "haniya_platform": ("Platform", platform, platform/"include", {"haniya_base", "SDL3::SDL3-static"},
                        [platform/"include", base/"include"]),
    "haniya_gpu": ("Gpu", gpu, gpu/"include", {"haniya_base", "haniya_platform", "Vulkan::Headers", "SDL3::SDL3-static",
                                                "${CMAKE_DL_LIBS}", "Tracy::TracyClient"},
                   [gpu/"include", platform/"include", base/"include"]),
    "haniya_shaders": ("Gpu", gpu, gpu/"include", {"haniya_base", "haniya_slang"}, [gpu/"include", base/"include"]),
    # G03: draws render frames with the RHI. It sees frames and the RHI, never scripts or raylib.
    "haniya_renderer": ("Renderer", renderer, renderer/"include", {"haniya_render", "haniya_gpu"},
                        [renderer/"include", render/"include", world/"include", base/"include", gpu/"include", platform/"include"]),
    # D-005: fonts, shaping and labels. FreeType and HarfBuzz stay out of its public headers.
    "haniya_text": ("Text", text, text/"include", {"haniya_render", "freetype", "harfbuzz", "harfbuzz-raster", "haniya_lines", "haniya_codecs"},
                    [text/"include", render/"include", world/"include", base/"include"]),
    "haniya_gameapi": ("GameAPI", gameapi, gameapi/"include", {"haniya_world", "haniya_render", "haniya_content", "haniya_lua", "nlohmann_json::nlohmann_json"},
                       [gameapi/"include", content/"include", render/"include", world/"include", base/"include"]),
    "haniya_script": ("Script", script, script/"include", {"haniya_world", "haniya_render", "haniya_content", "haniya_quickjs", "nlohmann_json::nlohmann_json"},
                      [script/"include", content/"include", render/"include", world/"include", base/"include"]),
    "haniya_extensions": ("Extensions", extensions, extensions/"include", {"haniya_script", "haniya_import", "${CMAKE_DL_LIBS}"},
                          [extensions/"include", script/"include", importers/"include", assets/"include", content/"include", render/"include", world/"include", base/"include"]),
    # M3-H: hands extensions the engine's Vulkan device. Only it, haniya_gpu and extensions themselves see Vulkan's headers.
    "haniya_native": ("Native", native, native/"include", {"haniya_extensions", "haniya_renderer", "Vulkan::Headers"},
                      [native/"include", extensions/"include", renderer/"include", gpu/"include", platform/"include", script/"include", importers/"include", assets/"include", content/"include",
                       render/"include", world/"include", base/"include"]),
    # M3-O: other computers. libcurl and ENet stay out of its public header.
    "haniya_net": ("Net", network, network/"include", {"haniya_script", "CURL::libcurl", "nlohmann_json::nlohmann_json", "ws2_32", "winmm", "iphlpapi"},
                   [network/"include", script/"include", content/"include", render/"include", world/"include", base/"include"]),
    "haniya_runtime": ("Runtime", runtime, runtime/"include", {"haniya_script", "haniya_extensions", "haniya_systems", "haniya_import", "haniya_schema", "haniya_net", "nlohmann_json::nlohmann_json"},
                       [runtime/"include", network/"include", extensions/"include", script/"include", systems/"include", importers/"include", assets/"include", content/"include", render/"include", world/"include", base/"include",
                        root/"Engine/Schema/include"]),  # The component descriptions of scene files.
    # M3-K: changes to scenes, for commands, the preview and editors. Nothing links it but tools and tests.
    "haniya_scene_operations": ("Operations", operations, operations/"include", {"haniya_runtime", "haniya_authoring", "nlohmann_json::nlohmann_json"},
                          [operations/"include", runtime/"include", extensions/"include", script/"include", systems/"include", importers/"include", assets/"include", content/"include", render/"include", world/"include", base/"include",
                           root/"Engine/Schema/include", root/"Authoring/include"]),
    # M3-A: the build graph. A development tool above the runtime; nothing links it but tools and tests.
    "haniya_cook": ("Cook", cook, cook/"include", {"haniya_runtime", "haniya_script_native", "haniya_zip", "nlohmann_json::nlohmann_json", "Threads::Threads"},
                    [cook/"include", script/"Native", runtime/"include", extensions/"include", script/"include", systems/"include", importers/"include", assets/"include", content/"include", render/"include", world/"include", base/"include"]),
}
# Fetched third-party sources and include directories a module may compile in, by label.
fetched = {"Gpu": ("${volk_SOURCE_DIR}", "${vma_SOURCE_DIR}/include"), "Content": ("${earcut_SOURCE_DIR}/include",), "Net": ("${PROJECT_BINARY_DIR}/generated/enet",)}
# Third-party headers a module may include, by label. Public headers never include them.
external = {"Base": {"immintrin.h", "cpuid.h", "intrin.h"},  # SHA-256 in hardware
            "GameAPI": {"lauxlib.h", "lua.h", "lualib.h", "nlohmann/json.hpp"},
            "Script": {"quickjs.h", "nlohmann/json.hpp", "windows.h", "pthread.h", "sys/resource.h"},  # the thread's real stack size
            "Extensions": {"windows.h", "dlfcn.h"},
            "Runtime": {"nlohmann/json.hpp", "windows.h", "unistd.h", "io.h"},  # installed memory, and files that are on the disk
            "Net": {"curl/curl.h", "enet.h", "nlohmann/json.hpp", "iphlpapi.h", "ifaddrs.h", "net/if.h"},  # the addresses of this computer
            "Operations": {"nlohmann/json.hpp"},
            "Cook": {"nlohmann/json.hpp", "windows.h", "fcntl.h", "sys/file.h", "unistd.h", "sys/wait.h", "miniz.h"},  # file locks between processes, and other programs
            "Content": {"mapbox/earcut.hpp", "meshoptimizer.h"},
            "Formats": {"webp/decode.h", "webp/demux.h", "lunasvg.h", "plutovg.h", "openexr.h", "basisu_transcoder.h", "basisu_astc_helpers.h", "basisu_astc_hdr_core.h", "zstd.h", "bcdec.h", "etcdec.h", "bc7enc.h", "rgbcx.h", "woff2/decode.h", "libdeflate.h", "ufbx.h", "pugixml.hpp", "draco/compression/decode.h"},
            "Import": {"windows.h", "dlfcn.h", "unistd.h", "nlohmann/json.hpp", "stb_image_write.h", "stb_image.h", "wuffs-v0.4.c", "vorbis/codec.h", "ogg/ogg.h", "opus_multistream.h", "dr_wav.h", "dr_mp3.h", "dr_flac.h", "cgltf.h", "meshoptimizer.h"},
            "Platform": {"SDL3/SDL.h", "SDL3/SDL_vulkan.h"},
            "Text": {"ft2build.h", "freetype/freetype.h", "freetype/ftoutln.h", "freetype/ftmodapi.h", "hb.h", "hb-ot.h", "hb-raster.h", "stb_image.h", "SheenBidi/SheenBidi.h", "linebreak.h", "graphemebreak.h"},
            "Gpu": {"dlfcn.h", "volk.h", "vk_mem_alloc.h", "SDL3/SDL_vulkan.h", "slang.h", "slang-com-ptr.h", "tracy/Tracy.hpp"}}


def check_target(source):
    source = re.sub(r'#[^\n]*', '', source)
    for command, body in re.findall(
            r'\b(target_link_libraries|target_sources|target_include_directories|add_library|add_dependencies)\s*\(([^)]*)\)',
            source, re.I):
        args = body.replace('"','').split()
        if not args or args[0] not in modules:
            continue
        label, directory, public, links, _ = modules[args[0]]
        for token in args[1:]:
            if token in ("PUBLIC","PRIVATE","INTERFACE","STATIC"):
                continue
            if command.lower() == "add_dependencies":
                raise ValueError(f"{label} build order -> " + token)
            if command.lower() == "target_link_libraries":
                if token in links:
                    continue
                raise ValueError(f"{label} link -> " + token)
            if token in ("SYSTEM",) or any(token == f or token.startswith(f + "/") for f in fetched.get(label, ())):
                continue
            if label == "Script" and token == "$" + "{PROJECT_BINARY_DIR}/generated":
                continue  # Engine/Script/Lib as byte arrays.
            if label == "Cook" and token.startswith("$" + "{PROJECT_BINARY_DIR}/generated"):
                continue  # Engine/Cook/Js as byte arrays and the digest of the engine's sources.
            if token.startswith("$" + "{CMAKE_CURRENT_SOURCE_DIR}/"):
                token = token.split("/",1)[1]
            target = (root/token).resolve()
            allowed = public if command.lower()=="target_include_directories" else directory
            if not target.is_relative_to(allowed):
                raise ValueError(f"{label} -> {command} -> {token}")


def owner(file):
    for item in modules.values():
        if file.is_relative_to(item[1]) and item[0] != "Gpu" or item[0] == "Gpu" and file.is_relative_to(gpu):
            return item
    raise ValueError(f"unknown module for {file}")


def check_headers(file, text):
    label, directory, public, _, readable = owner(file)
    for name in re.findall(r'^\s*#\s*include\s*[<"]([^">]+)', text, re.M):
        if re.fullmatch('[a-z0-9_]+',name) or name in ("math.h", "stddef.h", "stdint.h", "stdbool.h"):
            continue  # Standard library headers
        if name in external.get(label, ()) and not file.is_relative_to(public):
            continue
        if file == gpu/"Swapchain.cpp" and name == "SDL3/SDL_video.h":
            continue  # Validate the surface flags before creating an SDL Vulkan surface.
        if file == renderer/"Baked.cpp" and name == "BakedShaders.inc":
            continue  # Generated SPIR-V words; no compiler interface or source text.
        if name == "vulkan/vulkan.h" and file == extensions/"include"/"haniya"/"ext_vulkan.h":
            continue  # The optional header for extensions that use Vulkan; no other header includes it.
        if file.name == "Library.cpp" and label == "Script" and name == "ScriptLibrary.inc":
            continue  # Engine/Script/Lib as byte arrays.
        if label == "Script" and file.parent.name == "Native" and name in ("Opcodes.inc", "NativeHeaders.inc", "ScriptLibrary.inc"):
            continue  # The instructions of the script runtime, and headers and engine scripts as byte arrays.
        if label == "Cook" and file.parent == cook and name in ("CookScripts.inc", "EngineDigest.inc"):
            continue  # The same.
        candidates = [(d/name).resolve() for d in [file.parent, *readable]]
        allowed = readable if file.is_relative_to(public) else [directory, *readable]
        if not any(p.is_file() and any(p.is_relative_to(a) for a in allowed) for p in candidates):
            raise ValueError(f"{label} -> {file.relative_to(root)} -> {name}")


# Optional packages see the public headers for extensions and their own libraries, nothing else of the engine.
packages = {"physics-jolt": ("Jolt/", "VHACD.h"), "physics-box2d": ("box2d/",), "animation-gltf": (), "navigation-recast": ("Recast", "Detour"),
            "2d-kit": ("nlohmann/json.hpp",), "audio-streaming": ("dr_", "opus_multistream.h", "vorbis/codec.h")}


def check_package(folder, file, text):
    for name in re.findall(r'^\s*#\s*include\s*[<"]([^">]+)', text, re.M):
        if not (re.fullmatch("[a-z0-9_]+", name) or name in ("haniya/ext.hpp", "haniya/ext_table.hpp", "haniya/ext_save.hpp") or name.startswith(packages[folder]) or (file.parent/name).is_file()):
            raise ValueError(f"Packages/{folder} -> {file.name} -> {name}")


def rejects(fn, *args):
    try:
        fn(*args)
    except ValueError as error:
        if " -> " in str(error) and str(error).split(" ")[0] in {m[0] for m in modules.values()}:
            return
    raise RuntimeError("dependency guard accepted forbidden edge")


if __name__ == "__main__":
    check_target((root/"CMakeLists.txt").read_text(encoding="utf8"))
    for module in (root/"cmake").glob("*.cmake"):
        check_target(module.read_text(encoding="utf8"))
    for directory in {m[1] for m in modules.values()}:
        for path in directory.rglob("*"):
            if path.suffix in (".h",".hpp",".cpp",".inl",".cc"):
                check_headers(path,path.read_text(encoding="utf8"))
    for folder in (root/"Packages").iterdir():
        for path in (folder/"native").glob("*.[ch]pp"):
            check_package(folder.name, path, path.read_text(encoding="utf8"))
    try:
        check_package("physics-jolt", root/"Packages/physics-jolt/native/X.cpp", "#include <haniya/world/World.hpp>")
        raise RuntimeError("a package may include the engine")
    except ValueError:
        pass
    rejects(check_target, "target_link_libraries(haniya_base PRIVATE Presentation)")
    rejects(check_target, "add_dependencies(haniya_base haniya_editor)")
    rejects(check_headers,base/"include"/"Public.hpp",'#include "../Base.cpp"')
    rejects(check_headers,base/"Base.cpp",'#include "../../Graphics/Viewport.hpp"')
    rejects(check_target, "target_link_libraries(haniya_world PUBLIC haniya_schema)")
    rejects(check_target, "target_link_libraries(haniya_world PRIVATE raylib)")
    rejects(check_headers,world/"World.cpp",'#include <haniya/authoring/Hierarchy.hpp>')
    rejects(check_headers,world/"include"/"haniya"/"world"/"World.hpp",'#include "../../../World.cpp"')
    rejects(check_headers,base/"Base.cpp",'#include <haniya/world/World.hpp>')
    rejects(check_headers,network/"include"/"haniya"/"net"/"Network.hpp",'#include <curl/curl.h>')
    rejects(check_target, "target_link_libraries(haniya_net PUBLIC haniya_runtime)")
    rejects(check_headers,world/"World.cpp",'#include <haniya/systems/Physics.hpp>')
    rejects(check_target, "target_link_libraries(haniya_systems PUBLIC raylib)")
    rejects(check_headers,systems/"Physics.cpp",'#include "Engine/Collision.hpp"')
    rejects(check_target, "target_link_libraries(haniya_gameapi PRIVATE raylib)")
    rejects(check_target, "target_link_libraries(haniya_render PUBLIC haniya_systems)")
    rejects(check_headers,render/"Resources.cpp",'#include <raylib.h>')
    rejects(check_headers,gameapi/"include"/"haniya"/"gameapi"/"Modules.hpp",'#include <lua.h>')
    rejects(check_headers,gameapi/"Modules.cpp",'#include <haniya/systems/Physics.hpp>')
    # Assets lists inputs without a window, device or JSON library.
    rejects(check_target, "target_link_libraries(haniya_assets PRIVATE raylib)")
    rejects(check_target, "target_link_libraries(haniya_assets PRIVATE nlohmann_json::nlohmann_json)")
    rejects(check_target, "target_link_libraries(haniya_assets PUBLIC haniya_world)")
    rejects(check_target, "target_link_libraries(haniya_content PRIVATE haniya_import)")
    rejects(check_target, "target_link_libraries(haniya_import PRIVATE haniya_gpu)")
    rejects(check_headers, importers/"include"/"Public.hpp", "#include <cgltf.h>")
    rejects(check_headers,assets/"Importers.cpp",'#include <nlohmann/json.hpp>')
    rejects(check_headers,assets/"Dependencies.cpp",'#include "Engine/AssetPath.hpp"')
    # The RHI and platform layer hide Vulkan, SDL and Slang and never reach the world or raylib.
    rejects(check_headers,gpu/"include"/"haniya"/"gpu"/"Gpu.hpp",'#include <volk.h>')
    rejects(check_headers,gpu/"include"/"haniya"/"gpu"/"Shaders.hpp",'#include <slang.h>')
    rejects(check_headers,platform/"include"/"haniya"/"platform"/"Window.hpp",'#include <SDL3/SDL.h>')
    rejects(check_target, "target_link_libraries(haniya_gpu PRIVATE raylib)")
    rejects(check_target, "target_link_libraries(haniya_gpu PUBLIC haniya_world)")
    rejects(check_target, "target_link_libraries(haniya_platform PRIVATE haniya_gpu)")
    rejects(check_headers,gpu/"Device.cpp",'#include <haniya/world/World.hpp>')
    # Text hides FreeType and HarfBuzz and never reaches the device.
    rejects(check_headers,text/"include"/"haniya"/"text"/"Text.hpp",'#include <hb.h>')
    rejects(check_target, "target_link_libraries(haniya_text PRIVATE haniya_gpu)")
    rejects(check_headers,render/"Frame.cpp",'#include <haniya/text/Text.hpp>')
    rejects(check_headers,renderer/"include"/"Public.hpp",'#include "../Graph.hpp"')
    rejects(check_target, "target_link_libraries(haniya_renderer PRIVATE raylib)")
    rejects(check_target, "target_link_libraries(haniya_renderer PRIVATE haniya_shaders)")
    rejects(check_headers, script/"include"/"haniya"/"script"/"Host.hpp", '#include <quickjs.h>')
    rejects(check_headers, script/"include"/"haniya"/"script"/"Host.hpp", '#include <nlohmann/json.hpp>')
    rejects(check_headers, script/"include"/"haniya"/"script"/"Types.hpp", '#include <lua.h>')
    rejects(check_target, "target_link_libraries(haniya_script PRIVATE raylib)")
    rejects(check_target, "target_link_libraries(haniya_script PRIVATE haniya_lua)")
    rejects(check_target, "target_link_libraries(haniya_script PRIVATE haniya_gpu)")
    rejects(check_headers, runtime/"include"/"haniya"/"runtime"/"Project.hpp", '#include <nlohmann/json.hpp>')
    rejects(check_headers, runtime/"include"/"haniya"/"runtime"/"Session.hpp", '#include <quickjs.h>')
    rejects(check_headers, runtime/"include"/"haniya"/"runtime"/"Session.hpp", '#include <SDL3/SDL.h>')
    rejects(check_target, "target_link_libraries(haniya_runtime PRIVATE haniya_gpu)")
    rejects(check_target, "target_link_libraries(haniya_runtime PRIVATE haniya_platform)")
    rejects(check_target, "target_link_libraries(haniya_runtime PRIVATE haniya_text)")
    rejects(check_headers, extensions/"include"/"haniya"/"ext_abi.h", '#include <windows.h>')
    rejects(check_headers, extensions/"include"/"haniya"/"ext.hpp", '#include <quickjs.h>')
    rejects(check_headers, extensions/"include"/"haniya"/"extensions"/"Loader.hpp", '#include <dlfcn.h>')
    rejects(check_target, "target_link_libraries(haniya_extensions PRIVATE haniya_gpu)")
    # The builder may use the runtime, never the other way round, and has neither device nor compiler.
    rejects(check_target, "target_link_libraries(haniya_runtime PRIVATE haniya_cook)")
    rejects(check_target, "target_link_libraries(haniya_cook PRIVATE haniya_shaders)")
    rejects(check_headers, cook/"include"/"haniya"/"cook"/"Project.hpp", '#include <nlohmann/json.hpp>')
    rejects(check_headers, runtime/"Session.cpp", '#include <haniya/cook/Store.hpp>')
