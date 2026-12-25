"""Build, package and validate one native HaniyaEngine game. Results on stdout, logs on stderr."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import platform
import shutil
import stat
import subprocess
import sys
import tempfile
import zipfile


ROOT = Path(__file__).resolve().parents[1]
MANIFEST = "manifest.json"
COMMON = {"licenses/" + name for name in ("LICENSE", "ThirdParty.md", "json.txt", "lua.txt")}
RUNTIME = {
    "opengl": {"licenses/glfw.txt", "licenses/raylib.txt", "licenses/raylib-external.txt"},
    "vulkan": {"fonts/NotoSans-Regular.ttf"} | {"licenses/" + name for name in (
        "sdl3.txt", "volk.txt", "vma.txt", "vulkan-headers.txt", "Apache-2.0.txt", "Noto-OFL.txt",
        "freetype.txt", "harfbuzz.txt", "sheenbidi.txt", "libunibreak.txt", "stb.txt", "cgltf.txt", "dr_libs.txt", "jsmn.txt", "quickjs-ng.txt", "earcut.txt", "meshoptimizer.txt", "ogg.txt", "opus.txt", "vorbis.txt", "wuffs.txt", "curl.txt", "enet.txt", *(() if sys.platform == "win32" else ("mbedtls.txt",)))},
}


def digest(stream):
    sha = hashlib.sha256()
    for block in iter(lambda: stream.read(1024 * 1024), b""):
        sha.update(block)
    return sha.hexdigest()


def unique(pairs):
    result = {}
    for key, value in pairs:
        if key in result:
            raise ValueError(f"duplicate key {key}")
        result[key] = value
    return result


def check_paths(names):
    seen = set()
    for name in names:
        if not isinstance(name, str) or any(c in name for c in "\\:\0"):
            raise ValueError(f"invalid package path: {name}")
        if any(not part or part.endswith((" ", ".")) for part in name.split("/")):
            raise ValueError(f"invalid package path: {name}")
        if name.casefold() in seen:
            raise ValueError(f"duplicate or case-conflicting path: {name}")
        seen.add(name.casefold())


def references(scene,archive):
    if not isinstance(scene, dict) or scene.get("version") != 1 or not isinstance(scene.get("entities"), list):
        raise ValueError("invalid packaged scene")
    paths = set()
    for entity in scene["entities"]:
        for key in ("model", "texture"):
            if entity.get(key) is not None:
                paths.add(entity[key])
    if scene.get("script") is not None:
        paths.add(scene["script"])
    for cue in scene.get("audio", {}).values():
        if cue is not None:
            paths.add(cue["path"])
    for name in sorted(paths):
        if not name.lower().endswith(".gltf"):
            continue
        model = json.loads(archive.read(name), object_pairs_hook=unique)
        for buffer in model["buffers"]:
            uri = buffer["uri"]
            if uri.startswith("data:"):
                continue
            check_paths([uri])
            if not uri.lower().endswith(".bin"):
                raise ValueError(f"unsupported glTF buffer: {uri}")
            paths.add(name[:name.rfind("/")+1]+uri)
    check_paths(paths)
    return paths


def info(name, executable=False):
    # Fixed metadata: identical staged files yield identical archives with the same zlib.
    entry = zipfile.ZipInfo(name, (1980, 1, 1, 0, 0, 0))
    entry.create_system = 3
    entry.external_attr = (stat.S_IFREG | (0o755 if executable else 0o644)) << 16
    entry.compress_type = zipfile.ZIP_DEFLATED
    return entry


def dependency_list(items):
    """Native references (C01) as recorded by assetpack: sorted, closed over scene.json."""
    if not isinstance(items, list):
        raise ValueError("invalid dependency list")
    keys = ("from", "field", "to", "kind")
    if any(not isinstance(item, dict) or set(item) != set(keys) or
           not all(isinstance(item[key], str) for key in keys) for item in items):
        raise ValueError("invalid dependency list")
    items = sorted(items, key=lambda item: tuple(item[key] for key in keys))
    targets = {item["to"] for item in items}
    if any(item["from"] not in targets | {"scene.json"} for item in items):
        raise ValueError("dependency list references an unlisted source")
    return items, targets


def pack(stage, path, config, dependencies, backend):
    system = platform.system()
    player = "player.exe" if system == "Windows" else "player"
    manifest = {"format": 2, "system": system, "config": config, "entry": player, "files": {},
                "backend": backend,
                "dependencies": dependency_list(dependencies)[0]}
    with zipfile.ZipFile(path, "x") as archive:
        for file in sorted(stage.rglob("*"), key=lambda p: p.as_posix()):
            if file.is_symlink():
                raise ValueError(f"unexpected link: {file}")
            if file.is_dir():
                continue
            name = file.relative_to(stage).as_posix()
            with file.open("rb") as src:
                manifest["files"][name] = {"bytes": file.stat().st_size, "sha256": digest(src)}
                src.seek(0)
                with archive.open(info(name, name == player), "w") as output:
                    shutil.copyfileobj(src, output)
        document = json.dumps(manifest, sort_keys=True, indent=2, ensure_ascii=False) + "\n"
        archive.writestr(info(MANIFEST), document.encode("utf-8"))


def verify(archive):
    """Read-only: never extract or execute an externally supplied package."""
    check_paths(archive.namelist())
    for entry in archive.infolist():
        if not stat.S_ISREG(entry.external_attr >> 16):
            raise ValueError(f"not a regular packaged file: {entry.filename}")
    manifest = json.loads(archive.read(MANIFEST), object_pairs_hook=unique)
    if manifest["format"] not in (1, 2) or manifest["system"] not in ("Windows", "Linux"):
        raise ValueError("unsupported package format or platform")
    player = "player.exe" if manifest["system"] == "Windows" else "player"
    if manifest["entry"] != player or not (archive.getinfo(player).external_attr >> 16 & stat.S_IXUSR):
        raise ValueError("missing native player or executable permission")
    scene = json.loads(archive.read("scene.json"), object_pairs_hook=unique)
    found = references(scene,archive)
    if manifest["format"] == 2:
        # Format 2 records what the native dependency reader found when packing. This reader
        # is independent, so either one missing a file makes the package fail.
        declared = dependency_list(manifest["dependencies"])[1]
        if declared != found:
            raise ValueError("packaged dependency list and scene references disagree")
    elif "dependencies" in manifest:
        raise ValueError("unexpected dependency list in format 1")
    backend = manifest.get("backend", "opengl")  # Legacy formats predate backend selection.
    if backend not in RUNTIME:
        raise ValueError("unsupported player backend")
    expected = COMMON | RUNTIME[backend] | {player, "scene.json"} | found
    if set(archive.namelist()) != expected | {MANIFEST} or set(manifest["files"]) != expected:
        raise ValueError("archive, scene references and manifest disagree")
    total = 0
    for name in sorted(expected):
        entry = archive.getinfo(name)
        item = manifest["files"][name]
        if entry.file_size != item["bytes"] or not entry.file_size:
            raise ValueError(f"size mismatch: {name}")
        with archive.open(entry) as src:
            if digest(src) != item["sha256"]:
                raise ValueError(f"SHA-256 mismatch: {name}")
        total += entry.file_size
    return {"system": manifest["system"], "config": manifest["config"], "entry": player, "backend": backend,
            "revision": scene["revision"], "files": len(expected), "unpackedBytes": total}


def run(command, env=None, cwd=ROOT, timeout=1800):
    subprocess.run(command, env=env, cwd=cwd, stdout=sys.stderr, check=True, timeout=timeout)


def export(args):
    source = args.scene.resolve(strict=True)
    output = args.archive.absolute()
    if output.suffix != ".zip" or os.path.lexists(output):
        raise ValueError("choose a new .zip path")
    if args.package_only and args.replay:
        raise ValueError("--replay requires runtime verification")
    replay = args.replay.resolve(strict=True) if args.replay else None
    build = args.build_dir.resolve()
    if not args.reuse_build:
        run(["cmake", "-S", ROOT, "-B", build, f"-DCMAKE_BUILD_TYPE={args.config}"])
        run(["cmake", "--build", build, "--config", args.config, "--target", "game_package", "--parallel", "4"])
    output.parent.mkdir(parents=True, exist_ok=True)
    env = dict(os.environ, HANIYA_EXPORT_SCENE=str(source))
    env.pop("DESTDIR", None)
    with tempfile.TemporaryDirectory(dir=output.parent, prefix=".haniya-") as folder:
        work = Path(folder)
        stage, candidate = work / "game", work / "candidate.zip"
        listing = work / "dependencies.json"
        env["HANIYA_EXPORT_DEPENDENCIES"] = str(listing)
        run(["cmake", "--install", build, "--config", args.config, "--component", "Game",
             "--prefix", stage], env=env)
        if (stage / "scene.json").read_bytes() != source.read_bytes():
            raise ValueError("installed scene mismatch; rebuild the export tools")
        if not listing.is_file():
            raise ValueError("assetpack wrote no dependency list; rebuild the export tools")
        marker = build / "game-backend.txt"
        backend = marker.read_text(encoding="utf8").strip() if marker.exists() else "opengl"
        pack(stage, candidate, args.config, json.loads(listing.read_bytes(), object_pairs_hook=unique), backend)
        with zipfile.ZipFile(candidate) as archive:
            report = verify(archive)
            report["runtime"] = "not run"
            if not args.package_only:
                # Only run the exact artifact produced locally in this invocation.
                with tempfile.TemporaryDirectory(prefix="HaniyaEngine test ") as test:
                    game = Path(test) / "installed"
                    archive.extractall(game)
                    binary = game / report["entry"]
                    binary.chmod(0o755)
                    run([binary, "--smoke"], cwd=test, timeout=60)
                    report["runtime"] = "smoke passed"
                    if replay:
                        run([binary, "--verify-win", replay], cwd=test, timeout=120)
                        report["runtime"] = "smoke and win passed"
        # Publish only after all requested checks succeeded; never replace another export.
        os.link(candidate, output)
        return report


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    commands = parser.add_subparsers(dest="command", required=True)
    build = commands.add_parser("build")
    build.add_argument("scene", type=Path)
    build.add_argument("archive", type=Path)
    build.add_argument("--config", choices=("Debug","RelWithDebInfo","Release","MinSizeRel"), default="Release")
    build.add_argument("--build-dir", type=Path, default=ROOT / "build-export")
    build.add_argument("--reuse-build", action="store_true", help="Use an already built player and assetpack")
    build.add_argument("--replay", type=Path, help="Require the extracted game to win this replay")
    build.add_argument("--package-only", action="store_true", help="Skip native launch; only check files")
    commands.add_parser("verify").add_argument("archive", type=Path)
    args = parser.parse_args()
    try:
        if args.command == "build":
            report = export(args)
        else:
            with zipfile.ZipFile(args.archive) as archive:
                report = verify(archive)
                report["runtime"] = "not run"
        with args.archive.open("rb") as src:
            report.update(archive=str(args.archive), bytes=args.archive.stat().st_size, sha256=digest(src))
        print(json.dumps({"ok":True, "result":report}))
    except (OSError, KeyError, ValueError, TypeError, AttributeError, RuntimeError,
            subprocess.SubprocessError, zipfile.BadZipFile) as error:
        print(json.dumps({"ok":False, "error":str(error)}))
        return 1
    return 0


if __name__ == "__main__":
    for stream in (sys.stdout, sys.stderr):
        stream.reconfigure(encoding="utf8")  # Messages of the system may hold any letters.
    sys.exit(main())
