"""Packs a v2 project: the player, what `haniya build --out` makes of the project, and licenses."""
import argparse
import contextlib
import hashlib
import json
import os
import re
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import time
import zipfile

from V2Common import find_exe, find_ext_binary, is_safe_rel

FORBIDDEN_EXTS = {
    ".ts", ".tsx", ".mts", ".cts", ".map", ".pdb", ".lib", ".exp",
    ".cpp", ".cc", ".cxx", ".c", ".h", ".hpp", ".hh",
}
FORBIDDEN_NAMES = {"tsconfig.json", "package.json", "package-lock.json", "cmakelists.txt"}
FORBIDDEN_PREFIXES = ("tsc", "esbuild", "slang", "libslang")


def sha256_file(path: Path) -> str:
    h = hashlib.sha256()
    with path.open("rb") as f:
        for chunk in iter(lambda: f.read(65536), b""):
            h.update(chunk)
    return h.hexdigest()


@contextlib.contextmanager
def with_extensions(project_root: Path, manifest: dict, ext_dirs: list[Path]):
    """The project with its native extensions in place: itself, or a copy when they were built elsewhere."""
    binaries = {}
    for rel in (manifest.get("extensions") or []):
        if not is_safe_rel(rel):
            raise SystemExit(f"FAIL: unsafe extension path in manifest: {rel}")
        binary = find_ext_binary(project_root, rel, ext_dirs)
        if not binary:
            raise SystemExit(f"FAIL: extension '{rel}' not found in {[str(d) for d in ext_dirs]}")
        binaries[Path(rel).with_suffix(binary.suffix)] = binary
    if all((project_root / rel).resolve() == binary.resolve() for rel, binary in binaries.items()):
        yield project_root
        return
    with temporary(prefix="haniya-pack-project-") as td:
        copy = Path(td) / "project"
        shutil.copytree(project_root, copy, ignore=shutil.ignore_patterns("node_modules", ".git", ".haniya"))
        for rel, binary in binaries.items():
            (copy / rel).parent.mkdir(parents=True, exist_ok=True)
            shutil.copy2(binary, copy / rel)
        yield copy


@contextlib.contextmanager
def temporary(prefix: str):
    """A folder that goes away. Windows keeps a program that has just ended open for a moment, which is no failure."""
    folder = Path(tempfile.mkdtemp(prefix=prefix))
    try:
        yield str(folder)
    finally:
        until = time.monotonic() + 10
        while folder.exists():
            shutil.rmtree(folder, ignore_errors=True)
            if time.monotonic() > until:
                print(f"cannot remove {folder}, which is not needed any more", file=sys.stderr)
                break
            time.sleep(0.05)


def build_release(haniya: Path, project: Path, out: Path, map_path: Path, cache: str | None) -> dict:
    cmd = [str(haniya), "build", "--out", str(out), "--map", str(map_path), *(["--cache", cache] if cache else []), str(project)]
    proc = subprocess.run(cmd, capture_output=True, text=True, encoding="utf8", timeout=1800)
    try:
        report = json.loads(proc.stdout)
    except ValueError:
        report = {}
    report = report.get("result", report)
    if proc.returncode != 0 or "released" not in report:
        error = report.get("error")
        if isinstance(error, dict):
            error = f"{error['path']}: {error['message']}"
        raise SystemExit(f"FAIL: the project does not build: {error or proc.stdout + proc.stderr}")
    return report["released"]


def uses_cjk(stage: Path) -> bool:
    """Whether the modules or scenes hold Chinese, Japanese or Korean text, as characters or as \\u escapes."""
    text = "".join(p.read_text(encoding="utf8") for p in sorted([*stage.rglob("*.js"), *stage.rglob("*.json")]))
    codes = [ord(c) for c in set(text)] + [int(h, 16) for h in set(re.findall(r"\\u([0-9a-fA-F]{4})", text))]
    return any(0x3000 <= c <= 0x9FFF or 0xAC00 <= c <= 0xD7AF or 0xF900 <= c <= 0xFAFF or 0xFF00 <= c <= 0xFFEF for c in codes)


def copy_cjk_font(stage: Path, build_dir: Path, config: str, wanted: str) -> None:
    """The 8 MB fallback font that development tools always have; games get it when they show such text."""
    if wanted == "never" or (wanted == "auto" and not uses_cjk(stage)):
        return
    name = "NotoSansSC-Regular.otf"
    found = next((p for p in (build_dir / config / "fonts" / name, build_dir / "fonts" / name) if p.is_file()), None)
    if not found:
        raise SystemExit(f"FAIL: the project shows Chinese, Japanese or Korean text, but fonts/{name} is not in {build_dir}")
    shutil.copy2(found, stage / "fonts" / name)


def validate_stage(stage: Path, manifest: dict, repo: Path, build_dir: Path) -> None:
    player_name = "player.exe" if sys.platform == "win32" else "player"
    compiler = manifest["built"].get("shaderCompiler", False)
    for req in (player_name, "project.haniya", *(["licenses/slang.txt"] if compiler else []), *([manifest["built"]["shaders"]["file"]] if "shaders" in manifest["built"] else []), *([manifest["entry"]] if manifest.get("entry") else []),
                "licenses/quickjs-ng.txt", "licenses/earcut.txt", "licenses/meshoptimizer.txt", "licenses/ogg.txt", "licenses/vorbis.txt", "licenses/wuffs.txt", "licenses/curl.txt", "licenses/enet.txt", "licenses/LICENSE"):
        if not (stage / req).is_file():
            raise SystemExit(f"FAIL: packed stage missing required file: {req}")

    needles = []
    for folder in (repo, build_dir, Path.home()):
        for spelling in (folder.as_posix(), str(folder)):
            s = spelling.lower()
            if len(s) > 4 and s not in needles:
                needles.append(s)

    for p in sorted(stage.rglob("*")):
        if not p.is_file():
            continue
        rel = p.relative_to(stage)
        parts_lower = [part.lower() for part in rel.parts]
        name_lower = p.name.lower()
        if "node_modules" in parts_lower:
            raise SystemExit(f"FAIL: forbidden directory in package: {rel.as_posix()}")
        if p.suffix.lower() in FORBIDDEN_EXTS or name_lower in FORBIDDEN_NAMES:
            raise SystemExit(f"FAIL: forbidden file in package: {rel.as_posix()}")
        if not (compiler and "slang" in name_lower) and any(name_lower.startswith(pref) for pref in FORBIDDEN_PREFIXES):
            raise SystemExit(f"FAIL: forbidden tool/compiler binary in package: {rel.as_posix()}")
        if p.suffix.lower() in (".js", ".haniya", ".json"):
            text = p.read_text(encoding="utf8", errors="replace").lower()
            for n in needles:
                if n in text:
                    raise SystemExit(f"FAIL: embedded host path '{n}' in {rel.as_posix()}")


def write_zip(stage: Path, zip_path: Path) -> None:
    zip_path.parent.mkdir(parents=True, exist_ok=True)
    with zipfile.ZipFile(zip_path, "w", compression=zipfile.ZIP_DEFLATED, compresslevel=6) as zf:
        for p in sorted(stage.rglob("*")):
            if not p.is_file():
                continue
            rel = p.relative_to(stage).as_posix()
            info = zipfile.ZipInfo(rel, date_time=(2026, 1, 1, 0, 0, 0))
            info.compress_type = zipfile.ZIP_DEFLATED
            mode = p.stat().st_mode & 0o777
            info.external_attr = mode << 16
            zf.writestr(info, p.read_bytes())


def verify_package(repo: Path, build_dir: Path, zip_path: Path) -> dict:
    with temporary(prefix="haniya-pack-verify-") as td:
        ext_dir = Path(td) / "game"
        with zipfile.ZipFile(zip_path, "r") as zf:
            zf.extractall(ext_dir)
        if sys.platform != "win32":
            pl = ext_dir / "player"
            if pl.is_file():
                pl.chmod(pl.stat().st_mode | 0o755)
            for so in (ext_dir / "Extensions").rglob("*.so") if (ext_dir / "Extensions").is_dir() else ():
                so.chmod(so.stat().st_mode | 0o755)
        no_gl = subprocess.run([sys.executable, str(repo / "Tests" / "NoOpenGL.py"), str(build_dir), str(ext_dir)],
                               capture_output=True, text=True, encoding="utf8", errors="replace", timeout=120)
        if no_gl.returncode != 0:
            raise SystemExit(f"FAIL: NoOpenGL.py failed:\n{no_gl.stdout}{no_gl.stderr}")

        player = ext_dir / ("player.exe" if sys.platform == "win32" else "player")
        proj = ext_dir / "project.haniya"
        env = dict(os.environ, SDL_AUDIODRIVER="nonexistent")

        for label, extra in (
            ("--smoke", ["--smoke", str(proj)]),
            ("--hidden", ["--hidden", "--ticks", "10", str(proj)]),
            ("--startup", ["--startup", str(proj)]),
        ):
            proc = subprocess.run([str(player), *extra], cwd=str(ext_dir), env=env,
                                  capture_output=True, text=True, encoding="utf8", timeout=60)
            if proc.returncode != 0:
                raise SystemExit(f"FAIL: packed player {label} failed (rc={proc.returncode}):\n{proc.stdout}{proc.stderr}")
            if label == "--startup":
                startup = json.loads(proc.stdout.strip().splitlines()[-1])
                if startup["content"]["generators"][0] or startup["content"]["evaluated"][0]:
                    raise SystemExit(f"FAIL: the packed game makes static content: {startup['content']}")
        return startup


def main() -> int:
    ap = argparse.ArgumentParser(description="Package a Haniya v2 project into a standalone directory and ZIP.")
    ap.add_argument("project", help="Project directory or project.haniya")
    ap.add_argument("--build-dir", default="build-vk", help="CMake Vulkan build directory")
    ap.add_argument("--config", default="Release", help="Build configuration")
    ap.add_argument("--ext-dir", action="append", default=[], help="Directory containing compiled extension binaries")
    ap.add_argument("--out", required=True, help="Output directory for standalone package")
    ap.add_argument("--zip", help="Output ZIP path (defaults to <out>.zip)")
    ap.add_argument("--cjk-font", choices=("auto", "always", "never"), default="auto",
                    help="Pack the fallback font for Chinese, Japanese and Korean; auto looks for such text in the modules")
    ap.add_argument("--map", help="Where the way back to the sources goes, for developers (defaults to <out>.map.json); see haniya trace")
    ap.add_argument("--cache", help="Folder of the build cache (defaults to that of haniya build)")
    ap.add_argument("--verify", action="store_true", help="Extract to clean temp dir and verify player + NoOpenGL")
    args = ap.parse_args()

    repo = Path(__file__).resolve().parents[1]
    proj_arg = Path(args.project).resolve()
    manifest_path = proj_arg if proj_arg.is_file() else proj_arg / "project.haniya"
    if not manifest_path.is_file():
        raise SystemExit(f"FAIL: missing {manifest_path}")
    project_root = manifest_path.parent
    manifest = json.loads(manifest_path.read_text(encoding="utf8"))
    if manifest.get("format") != 2 and "projectId" not in manifest:
        raise SystemExit(f"FAIL: {manifest_path} is not format 2")

    build_dir = Path(args.build_dir)
    if not build_dir.is_absolute():
        build_dir = (repo / build_dir).resolve()
    out_dir = Path(args.out).resolve()
    zip_path = Path(args.zip).resolve() if args.zip else out_dir.with_suffix(".zip")

    haniya = find_exe(build_dir, args.config, "haniya")
    if not haniya:
        raise SystemExit(f"FAIL: haniya, which builds the project, is not in {build_dir}")

    if out_dir.exists():
        shutil.rmtree(out_dir)
    out_dir.mkdir(parents=True, exist_ok=True)

    # Games that write shaders while they run come with the compiler, others without.
    compiler = manifest.get("build", {}).get("shaderCompiler", False)
    for component in ("Player", *(("PlayerShaders",) if compiler else ())):
        inst = subprocess.run(
            ["cmake", "--install", str(build_dir), "--config", args.config, "--component", component, "--prefix", str(out_dir)],
            capture_output=True, text=True, encoding="utf8", errors="replace", timeout=120)
        if inst.returncode != 0:
            raise SystemExit(f"FAIL: cmake --install {component} failed:\n{inst.stdout}{inst.stderr}")
    if compiler:
        suffix = ".exe" if sys.platform == "win32" else ""
        (out_dir / f"player-shaders{suffix}").replace(out_dir / f"player{suffix}")

    ext_dirs = [Path(d).resolve() for d in args.ext_dir] + [
        build_dir / "extensions" / args.config,
        build_dir / "extensions",
        project_root / "Extensions",
    ]
    map_path = Path(args.map).resolve() if args.map else out_dir.with_name(out_dir.name + ".map.json")
    with with_extensions(project_root, manifest, ext_dirs) as source, temporary(prefix="haniya-pack-release-") as td:
        release = Path(td) / "release"
        released = build_release(haniya, source, release, map_path, args.cache)
        shutil.copytree(release, out_dir, dirs_exist_ok=True)
    manifest = json.loads((out_dir / "project.haniya").read_text(encoding="utf8"))
    ext_bytes = sum(p.stat().st_size for p in out_dir.rglob("*") if p.suffix in (".dll", ".so", ".dylib"))

    copy_cjk_font(out_dir, build_dir, args.config, args.cjk_font)
    validate_stage(out_dir, manifest, repo, build_dir)

    entries = []
    unpacked_bytes = 0
    for p in sorted(out_dir.rglob("*")):
        if not p.is_file():
            continue
        sz = p.stat().st_size
        unpacked_bytes += sz
        entries.append({"path": p.relative_to(out_dir).as_posix(), "bytes": sz, "sha256": sha256_file(p)})
    (out_dir / "manifest.json").write_text(json.dumps({"format": 2, "files": entries}, indent=2), encoding="utf8")
    unpacked_bytes += (out_dir / "manifest.json").stat().st_size

    write_zip(out_dir, zip_path)

    player_path = out_dir / ("player.exe" if sys.platform == "win32" else "player")
    summary = {
        "project": manifest["name"],
        "out": str(out_dir),
        "zip": str(zip_path),
        "playerBytes": player_path.stat().st_size,
        "extBytes": ext_bytes,
        "unpackedBytes": unpacked_bytes,
        "zipBytes": zip_path.stat().st_size,
        "fileCount": len(entries) + 1,
        "map": str(map_path),
        "staticAssets": released["staticAssets"],
        "removedModules": released["removedModules"],
        "notes": released["notes"],
    }
    if args.verify:
        summary["startup"] = verify_package(repo, build_dir, zip_path)
    print(json.dumps(summary))
    return 0


if __name__ == "__main__":
    for stream in (sys.stdout, sys.stderr):
        stream.reconfigure(encoding="utf8")  # Messages of the system may hold any letters.
    raise SystemExit(main())
