"""G04-D1: record configured edges and registrations; never count registration as a pass."""
from collections import deque
import json
from pathlib import Path
import platform
import re
import subprocess
import sys

from Dependencies import modules

BASE = "Base World Digest Schedule Systems Transport Render Frame Assets Dependencies BuildInventory"
COMMON = """GameAPI V1GameModule Scene Simulation Collision Hierarchy Objectives Animation Replay
ScriptState Rotation AuthorWorkflow Journal Session Overrides Generation AuthorHierarchy Identity Schema"""
VULKAN = "Text Gpu GpuUnavailable Rhi Renderer Stage3DemoVulkan"
LEGACY = {
    "assets": "Audio Glb Models Obj Textures Export",
    "operations": "Agent Checks Dispatch Feedback Inbox Migration Projects Proposals Script",
    "games": "V1Compatibility V1Game Street Stage3Demo",
    "desktop": "Culling FrameRender Graphics Panels RotatedPicking Studio",
}
DISPLAY = set("Feedback FrameRender RotatedPicking Panels Culling Graphics".split())
PRODUCTS = {"assetpack", "haniya", "player", "HaniyaEngineDesktop"}
# Only the old paths through these specific edges are allowed, not arbitrary paths
# to the same endpoints. In particular player -> assetpack is NOT a link.
EXCEPTIONS = {
    "haniya_operations": {"haniya_graphics", "haniya_audio"},
    "haniya_graphics": {"raylib"},
    "haniya_audio": {"raylib"},
}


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


def guard(graph, legacy):
    for start in ("assetpack", "haniya_operations", "haniya_assets_cli", "haniya_assets"):
        for path in [[start], *paths(graph, start)]:
            src = path[-1]
            for dst in graph.get(src, []):
                if legacy and dst in EXCEPTIONS.get(src, ()):
                    continue
                if dst not in {"haniya_base", "haniya_assets", "haniya_core", "haniya_lua",
                               "haniya_decode", "haniya_codecs", "nlohmann_json::nlohmann_json", "m"}:
                    raise ValueError("unexpected offline link: " + " -> ".join(path + [dst]))


def snapshot(build, config):
    cache = (build/"CMakeCache.txt").read_text(encoding="utf8")
    def enabled(key):
        return bool(re.search(rf"^HANIYA_{key}:BOOL=(ON|YES|TRUE|1)$", cache, re.M | re.I))
    base = enabled("BASE_ONLY")
    gl = not base and enabled("RENDER_OPENGL")
    vk = not base and enabled("RENDER_VULKAN")
    display = enabled("GRAPHICS_TESTS")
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
                graphicsTests=display, targets=targets, components=components,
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
        expected.update({"Glb", "Obj", "AssetPack"})
        required.update({"assetpack", "haniya_decode", "haniya_codecs"})
        require("install components", {"Tools"}, components)
        required.update("haniya_core haniya_gameapi haniya_document haniya_v1next".split())
        if not gl:
            expected.add("NoOpenGL")
    if vk:
        require("install components", {"Editor"}, components)
        required.update("haniya_gpu haniya_platform haniya_renderer haniya_text haniya_shaders".split())
        expected.update(VULKAN.split())
        if display:
            expected.add("Window")
    if gl:
        required.update(PRODUCTS)
        expected.update(set(migration) - (set() if display else DISPLAY))
        require("install components", {"Editor", "Game"}, components)
        require("player build order", {"notices_file"},
                targets.get("player", {}).get("MANUALLY_ADDED_DEPENDENCIES", []))
        require("package inputs", {"assetpack", "player"},
                targets.get("game_package", {}).get("MANUALLY_ADDED_DEPENDENCIES", []))
        if any("assetpack" in targets.get("player", {}).get(key, [])
               for key in ("linkClosure", "MANUALLY_ADDED_DEPENDENCIES")):
            raise ValueError("player depends on the packer")
    if vk and gl:
        required.add("RenderTrial")
    require("targets", required, targets)
    require("tests", expected, names)
    guard(graph, gl)


if __name__ == "__main__":
    for fn, args in [(require, ("targets", PRODUCTS, PRODUCTS - {"player"})),
                     (guard, ({"assetpack": ["haniya_audio", "haniya_core"],
                               "haniya_audio": ["raylib"], "haniya_core": ["raylib"]}, True))]:
        try:
            fn(*args)
        except ValueError:
            continue
        raise RuntimeError("accepted invalid inventory")
    snapshot(Path(sys.argv[1]).resolve(), sys.argv[2] or "Release")
