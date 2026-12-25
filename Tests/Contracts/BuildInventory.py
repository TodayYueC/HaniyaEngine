"""G04-D1: record configured edges and registrations; never count registration as a pass."""
from collections import deque
import json
from pathlib import Path
import platform
import re
import subprocess
import sys

from Dependencies import modules

BASE = "Base World Digest Schedule Systems Transport Render Frame IncrementalFrame OpenRender TextureQueue Assets Dependencies BuildInventory"
COMMON = """GameAPI ScriptHost Extensions V2Runtime SceneFiles Cook CookProject Release V1GameModule Scene Simulation Collision Hierarchy Objectives Animation Replay
ScriptState Rotation AuthorWorkflow Journal Session Overrides Generation AuthorHierarchy Identity Schema"""
VULKAN = "Text Gpu GpuUnavailable Rhi Renderer Stage3DemoVulkan InFlight OpenRenderer DualLayerShader RenderGraph Atmosphere BakedVariants BakedDraw Presentation Observation"
LEGACY = {
    "assets": "Audio Glb Models Obj Textures Export",
    "operations": "Agent Checks Dispatch Feedback Inbox Migration Projects Proposals Script",
    "games": "V1Compatibility V1Game Street Stage3Demo",
    "desktop": "Culling FrameRender Graphics Panels RotatedPicking Studio",
}
DISPLAY = set("Feedback FrameRender RotatedPicking Panels Culling Graphics".split())
PRODUCTS = {"assetpack", "haniya", "player", "HaniyaEngineDesktop"}


def require(kind, expected, actual):
    missing = sorted(set(expected) - set(actual))
    if missing:
        raise ValueError(f"missing {kind}: {', '.join(missing)}")


def paths(graph, start):
    queue = deque([[start]])
    seen = {start}
    while queue:
        path = queue.popleft()
        for dep in graph.get(path[-1], []):
            if dep not in seen:
                seen.add(dep)
                queue.append(path + [dep])
                yield path + [dep]


def guard(graph, desktop):
    roots = {"assetpack", "haniya_operations", "haniya_assets_cli", "haniya_assets", "haniya_decode", "OfflineCommandTests"}
    if not desktop:
        roots.add("haniya")
    for start in roots:
        for path in [[start], *paths(graph, start)]:
            src = path[-1]
            for dst in graph.get(src, []):
                if dst not in {"haniya_base", "haniya_assets", "haniya_core", "haniya_lua",
                               "haniya_operations", "haniya_decode", "haniya_codecs", "nlohmann_json::nlohmann_json", "m", "Threads::Threads"}:  # The last two are of the system.
                    raise ValueError("unexpected offline link: " + " -> ".join(path + [dst]))


def snapshot(build, config):
    cache = (build/"CMakeCache.txt").read_text(encoding="utf8")
    def enabled(key):
        return bool(re.search(rf"^HANIYA_{key}:BOOL=(ON|YES|TRUE|1)$", cache, re.M | re.I))
    base = enabled("BASE_ONLY")
    gl = not base and enabled("RENDER_OPENGL")
    vk = not base and enabled("RENDER_VULKAN")
    display = enabled("GRAPHICS_TESTS")
    tools = not base and enabled("BUILD_TOOLS")
    player = not base and enabled("BUILD_PLAYER")
    editor = not base and enabled("BUILD_EDITOR")
    compat = not base and enabled("BUILD_GL_COMPAT")
    targets = {}
    for row in (build/"targets.tsv").read_text(encoding="utf8").splitlines():
        name, key, value = row.split("\t", 2)
        targets.setdefault(name, {}).setdefault(key, []).append(value)
    graph = {}
    for name, info in targets.items():
        links = info.get("LINK_LIBRARIES", []) + info.get("INTERFACE_LINK_LIBRARIES", [])
        graph[name] = sorted({re.sub(r"^\$<LINK_ONLY:(.*)>$", r"\1", link) for link in links})
    for name, info in targets.items():
        info["linkClosure"] = sorted(p[-1] for p in paths(graph, name))
    tests = json.loads(subprocess.check_output(
        ["ctest", "-C", config, "--show-only=json-v1"], cwd=build))["tests"]
    names = sorted(t["name"] for t in tests if not any(
        p["name"] == "DISABLED" and p["value"] for p in t["properties"]))
    install = (build/"cmake_install.cmake").read_text(encoding="utf8")
    components = sorted(set(re.findall(r'CMAKE_INSTALL_COMPONENT STREQUAL "([^"]+)"', install)))
    headers = {name: sorted(f.relative_to(public).as_posix() for f in public.rglob("*") if f.is_file())
               for name, (_, _, public, _, _) in modules.items()}
    migration = {test: {"owner": owner, "registeredAs": test if test in names else None}
                 for owner, group in LEGACY.items() for test in group.split()}
    data = dict(platform=platform.system(), config=config, base=base, opengl=gl, vulkan=vk,
                graphicsTests=display, tools=tools, player=player, editor=editor, targets=targets, components=components,
                headers=headers, registered=names, migration=migration,
                missingProducts=sorted(PRODUCTS - targets.keys()) if not base else [])
    (build/"inventory.json").write_text(json.dumps(data, indent=2) + "\n", encoding="utf8")
    print(f"{len(targets)} targets, {len(names)} tests, install: {components}")
    print("Missing products:", data["missingProducts"])
    print("Unregistered legacy tests:", sorted(set(migration) - set(names)))
    for name in sorted(PRODUCTS | {"haniya_operations"}):
        for path in paths(graph, name):
            print(" -> ".join(path))
    expected = set(BASE.split())
    required = set("haniya_base haniya_assets haniya_assets_cli haniya_render haniya_world haniya_systems".split())
    if not base:
        expected.update(COMMON.split())
        expected.update({"Glb", "Obj", "Content", "ContentGraph", "Formats", "ModelFormats"})
        required.update({"haniya_decode", "haniya_codecs", "haniya_import", "haniya_content"})
        required.update("haniya_core haniya_gameapi haniya_script haniya_extensions haniya_runtime haniya_cook haniya_document haniya_v1next".split())
        if not gl:
            expected.add("NoOpenGL")
    if tools or editor:
        expected.update({"Street", "V1Game", "V1Compatibility"})
        expected.update(set(LEGACY["operations"].split()) - {"Feedback", "Script"})
        required.update({"haniya_operations", "haniya"})
    if tools:
        required.update({"assetpack", "contentc"})
        expected.add("ContentCommand")
        require("content compiler", {"haniya_import", "haniya_content", "haniya_assets", "haniya_codecs"},
                targets.get("contentc", {}).get("linkClosure", []))
        expected.update({"AssetPack", "Audio", "Models", "Textures", "Script"})
        require("install components", {"Tools"}, components)
        if not editor:
            expected.add("OfflineCommand")
    if vk or gl:
        expected.update({"Text", "Platform"})
        if enabled("BUILD_RENDER_TRIAL"):
            required.add("RenderTrial")
    if vk:
        required.update("haniya_gpu haniya_platform haniya_renderer haniya_text haniya_shaders".split())
        expected.update(VULKAN.split())
        if display:
            expected.add("Window")
    if compat:
        required.update({"haniya_gl_compat", "player_gl", "haniya_glad33"})
        expected.update({"GlCompat", "SdlPlayback", "Presentation"})
        if display:
            expected.update({"GlCompatPixels", "GlWinOrchard", "GlWinValley", "GlWinGlide"})
        if {"raylib", "haniya_gpu", "haniya_editor", "haniya_shaders"}.intersection(
                targets.get("player_gl", {}).get("linkClosure", [])):
            raise ValueError("SDL compatibility player links a legacy or Vulkan dependency")
    if gl and (not compat or player or editor or enabled("BUILD_RENDER_TRIAL")):
        expected.add("Stage3Demo")
        if display:
            expected.update({"FrameRender", "RotatedPicking"})
    if editor:
        required.update({"HaniyaEngineDesktop", "haniya_editor", "haniya_imgui"})
        expected.add("Studio")
        if gl:
            if display:
                expected.update(DISPLAY)
        else:
            required.add("haniya_vulkan_ui")
            if display:
                expected.update({"Feedback", "Graphics", "VulkanCommand"})
        require("install components", {"Editor"}, components)
    if player:
        required.add("player")
        require("install components", {"Player"}, components)
        if gl:
            require("player build order", {"notices_file"},
                    targets.get("player", {}).get("MANUALLY_ADDED_DEPENDENCIES", []))
        elif vk:
            expected.add("SdlPlayback")
            require("player runtime", {"haniya_baked_materials", "haniya_sdl_audio", "haniya_presentation"},
                    targets.get("player", {}).get("linkClosure", []))
        if tools:
            expected.add("Export")
            require("install components", {"Game"}, components)
            require("package inputs", {"assetpack", "player"},
                    targets.get("game_package", {}).get("MANUALLY_ADDED_DEPENDENCIES", []))
        if any("assetpack" in targets.get("player", {}).get(key, [])
               for key in ("linkClosure", "MANUALLY_ADDED_DEPENDENCIES")):
            raise ValueError("player depends on the packer")
        # Players decode asset.* files themselves; the content compiler stays a tool.
        forbidden = {"contentc", "haniya_editor", "haniya_operations", "haniya_imgui", "haniya_slang", "haniya_shaders",
                     "haniya_material_compiler", "BakeShaders", "haniya_cook"}
        if forbidden.intersection(targets.get("player", {}).get("linkClosure", [])):
            raise ValueError("player links an authoring or shader development library")
    unexpected = PRODUCTS.intersection(targets) - required
    if unexpected:
        raise ValueError(f"unexpected products: {sorted(unexpected)}")
    require("targets", required, targets)
    require("tests", expected, names)
    guard(graph, editor or vk)


if __name__ == "__main__":
    for fn, args in [(require, ("targets", PRODUCTS, PRODUCTS - {"player"})),
                     (guard, ({"assetpack": ["haniya_decode"], "haniya_decode": ["raylib"]}, True)),
                     (guard, ({"haniya_operations": ["haniya_graphics"]}, True))]:
        try:
            fn(*args)
        except ValueError:
            continue
        raise RuntimeError("accepted invalid inventory")
    snapshot(Path(sys.argv[1]).resolve(), sys.argv[2] or "Release")
