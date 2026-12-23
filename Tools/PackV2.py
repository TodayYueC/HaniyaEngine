"""Minimal v2 standalone packager: bundles player, project, dist JS, assets, extensions, and licenses."""
import argparse
import hashlib
import json
import os
import re
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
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


def copy_rel(src_root: Path, dst_root: Path, rel: str) -> None:
    if not is_safe_rel(rel):
        raise SystemExit(f"FAIL: unsafe declared project path: {rel}")
    src = src_root / rel
    if not src.is_file() or not src.resolve().is_relative_to(src_root.resolve()):
        raise SystemExit(f"FAIL: missing or escaping declared project file: {rel}")
    dst = dst_root / rel
    dst.parent.mkdir(parents=True, exist_ok=True)
    shutil.copy2(src, dst)


def copy_read_files(project_root: Path, stage: Path, build_dir: Path, config: str) -> None:
    """Adds files that asset.* and operators read from anywhere in the project, not only from assetsDir."""
    runtime_tests = find_exe(build_dir, config, "RuntimeTests")
    if not runtime_tests:
        print(f"WARN: RuntimeTests not found in {build_dir}; only declared files and folders are packed", file=sys.stderr)
        return
    proc = subprocess.run([str(runtime_tests), "--list-files", str(stage / "project.haniya"), str(project_root)],
                          capture_output=True, text=True, encoding="utf8", timeout=600)
    if proc.returncode != 0:
        raise SystemExit(f"FAIL: the project does not load:\n{proc.stdout}{proc.stderr}")
    for rel in proc.stdout.splitlines():
        if not (stage / rel).is_file():
            copy_rel(project_root, stage, rel)


def uses_cjk(stage: Path) -> bool:
    """Whether the modules hold Chinese, Japanese or Korean text, as characters or as \\u escapes."""
    text = "".join(p.read_text(encoding="utf8") for p in sorted(stage.rglob("*.js")))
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
    for req in (player_name, "project.haniya", manifest["entry"],
                "licenses/quickjs-ng.txt", "licenses/earcut.txt", "licenses/LICENSE"):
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
        if any(name_lower.startswith(pref) for pref in FORBIDDEN_PREFIXES):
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
    with tempfile.TemporaryDirectory(prefix="haniya-pack-verify-") as td:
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
                               capture_output=True, text=True, timeout=120)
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
                                  capture_output=True, text=True, timeout=60)
            if proc.returncode != 0:
                raise SystemExit(f"FAIL: packed player {label} failed (rc={proc.returncode}):\n{proc.stdout}{proc.stderr}")
            if label == "--startup":
                startup = json.loads(proc.stdout.strip().splitlines()[-1])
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
    ap.add_argument("--verify", action="store_true", help="Extract to clean temp dir and verify player + NoOpenGL")
    args = ap.parse_args()

    repo = Path(__file__).resolve().parents[1]
    proj_arg = Path(args.project).resolve()
    manifest_path = proj_arg if proj_arg.is_file() else proj_arg / "project.haniya"
    if not manifest_path.is_file():
        raise SystemExit(f"FAIL: missing {manifest_path}")
    project_root = manifest_path.parent
    manifest = json.loads(manifest_path.read_text(encoding="utf8"))
    if manifest.get("format") != 2:
        raise SystemExit(f"FAIL: {manifest_path} is not format 2")

    build_dir = Path(args.build_dir)
    if not build_dir.is_absolute():
        build_dir = (repo / build_dir).resolve()
    out_dir = Path(args.out).resolve()
    zip_path = Path(args.zip).resolve() if args.zip else out_dir.with_suffix(".zip")

    if out_dir.exists():
        shutil.rmtree(out_dir)
    out_dir.mkdir(parents=True, exist_ok=True)

    inst = subprocess.run(
        ["cmake", "--install", str(build_dir), "--config", args.config, "--component", "Player", "--prefix", str(out_dir)],
        capture_output=True, text=True, timeout=120)
    if inst.returncode != 0:
        raise SystemExit(f"FAIL: cmake --install Player failed:\n{inst.stdout}{inst.stderr}")

    shutil.copy2(manifest_path, out_dir / "project.haniya")
    entry_rel = manifest.get("entry", "")
    modules_dir = manifest.get("modulesDir", "dist")
    if not is_safe_rel(entry_rel) or not is_safe_rel(modules_dir):
        raise SystemExit(f"FAIL: unsafe entry or modulesDir in manifest: {entry_rel!r}, {modules_dir!r}")
    src_mod = project_root / modules_dir
    if not src_mod.is_dir() or not src_mod.resolve().is_relative_to(project_root.resolve()):
        raise SystemExit(f"FAIL: missing or escaping transpiled modulesDir: {src_mod}")
    for js in sorted(src_mod.rglob("*.js")):
        if js.name.endswith(".test.js"):  # Only `haniya test` loads these.
            continue
        rel = js.relative_to(project_root)
        dst = out_dir / rel
        dst.parent.mkdir(parents=True, exist_ok=True)
        shutil.copy2(js, dst)

    for rel in (manifest.get("sounds") or {}).values():
        copy_rel(project_root, out_dir, rel)
    for rel in (manifest.get("fonts") or {}).values():
        copy_rel(project_root, out_dir, rel)
    for opt_dir in (manifest.get("assetsDir", "Assets"), manifest.get("shadersDir", "Shaders")):
        if not is_safe_rel(opt_dir):
            raise SystemExit(f"FAIL: unsafe optional directory in manifest: {opt_dir}")
        src_opt = project_root / opt_dir
        if src_opt.exists() or src_opt.is_symlink():
            if not src_opt.resolve().is_relative_to(project_root.resolve()):
                raise SystemExit(f"FAIL: escaping optional directory in manifest: {opt_dir}")
            if src_opt.is_dir():
                shutil.copytree(src_opt, out_dir / opt_dir, dirs_exist_ok=True)

    ext_dirs = [Path(d).resolve() for d in args.ext_dir] + [
        build_dir / "extensions" / args.config,
        build_dir / "extensions",
        project_root / "Extensions",
    ]
    ext_bytes = 0
    for rel in (manifest.get("extensions") or []):
        if not is_safe_rel(rel):
            raise SystemExit(f"FAIL: unsafe extension path in manifest: {rel}")
        bin_path = find_ext_binary(project_root, rel, ext_dirs)
        if not bin_path:
            raise SystemExit(f"FAIL: extension '{rel}' not found in {[str(d) for d in ext_dirs]}")
        dst = out_dir / Path(rel).with_suffix(bin_path.suffix)
        dst.parent.mkdir(parents=True, exist_ok=True)
        shutil.copy2(bin_path, dst)
        ext_bytes += dst.stat().st_size

    copy_cjk_font(out_dir, build_dir, args.config, args.cjk_font)
    copy_read_files(project_root, out_dir, build_dir, args.config)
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
    }
    if args.verify:
        summary["startup"] = verify_package(repo, build_dir, zip_path)
    print(json.dumps(summary))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
