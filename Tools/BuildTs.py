"""Typecheck and transpile a v2 TypeScript project (src/ -> dist/) using local tsc + esbuild."""
import argparse
import contextlib
import json
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys
import tempfile

import TsPackages
from V2Common import find_exe, find_ext_binary, find_ts_tool, is_safe_rel


def dump(build_dir: Path, config: str, project: Path, out: Path) -> str:
    """The declarations a project sees. Builds without graphics have no v2 command, but a test program that writes the same."""
    haniya, tests = find_exe(build_dir, config, "haniya"), find_exe(build_dir, config, "RuntimeTests")
    attempts = ([[str(haniya), "dts", "--out", str(out), str(project)]] if haniya else []) + ([[str(tests), "--dump-dts", str(project), str(out)]] if tests else [])
    if not attempts:
        raise SystemExit(f"FAIL: haniya is not in {build_dir}; build it first, or name its folder with --build-dir")
    said = ""
    for command in attempts:
        done = subprocess.run(command, capture_output=True, text=True, encoding="utf8", errors="replace", timeout=60)
        if done.returncode == 0:
            return out.read_text(encoding="utf8")
        said = said or done.stdout + done.stderr
    raise SystemExit(f"FAIL: no declarations for {project}:\n{said}")


def generate_dts(project_root: Path, manifest: dict, build_dir: Path, config: str, ext_dirs: list[Path], tmp: Path) -> str:
    extensions = manifest.get("extensions") or []
    out_dts = tmp / "dump.d.ts"
    if not extensions:
        return dump(build_dir, config, project_root, out_dts)
    # The libraries may be somewhere else while they are being written.
    stage = tmp / "dts_stage"
    stage.mkdir(parents=True)
    for rel in extensions:
        if not is_safe_rel(rel):
            raise SystemExit(f"FAIL: unsafe extension path in manifest: {rel}")
        src_bin = find_ext_binary(project_root, rel, ext_dirs)
        if not src_bin:
            raise SystemExit(f"FAIL: compiled extension '{rel}' not found in {[str(d) for d in ext_dirs]}")
        dst = stage / Path(rel).with_suffix(src_bin.suffix)
        dst.parent.mkdir(parents=True, exist_ok=True)
        shutil.copy2(src_bin, dst)
    entry = manifest.get("entry", "dist/main.js")
    if is_safe_rel(entry):
        (stage / entry).parent.mkdir(parents=True, exist_ok=True)
        (stage / entry).write_text("", encoding="utf8")
    seen = {"id": "0" * 32, "name": "dts_probe", "version": "0.1.0", "entry": entry, "modulesDir": "dist", "extensions": extensions, "actions": {}}
    (stage / "project.haniya").write_text(json.dumps({"format": 2} | {key: manifest.get(key, value) for key, value in seen.items()}), encoding="utf8")
    return dump(build_dir, config, stage, out_dts)


def start_typecheck(tsc: str, src_dir: Path, dts_file: Path, tmp: Path, cache: Path | None) -> subprocess.Popen:
    options = {
        "target": "ES2022",
        "module": "ESNext",
        "moduleResolution": "bundler",
        "strict": True,
        "skipLibCheck": False,
        "noEmit": True,
        "types": [],
        "baseUrl": str(tmp),
        "paths": {"@haniya/engine": [str(dts_file)]},
    }
    if cache:  # What has not changed since the last time is not checked again.
        options |= {"incremental": True, "tsBuildInfoFile": str(cache)}
    config = tmp / "tsconfig.json"
    config.write_text(json.dumps({"compilerOptions": options, "include": [f"{src_dir.as_posix()}/**/*.ts"]}, indent=2), encoding="utf8")
    script, node = Path(tsc).parent.parent / "typescript" / "bin" / "tsc", shutil.which("node")
    command = [node, str(script)] if node and script.is_file() else [tsc]  # Without a shell in between it can be stopped.
    return subprocess.Popen([*command, "-p", str(config)], stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, encoding="utf8", errors="replace")


def syntax_errors(text: str, folder: Path) -> str:
    """What esbuild, run in the folder, says about scripts, in the form of tsc."""
    found = re.findall(r"\[ERROR\] (.+)\n\s+(\S.*?):(\d+):(\d+):\n", text)
    return "\n".join(f"{(folder / path).as_posix()}({line},{int(column) + 1}): error: {what}" for what, path, line, column in found)


def transpile(esbuild: str, project_root: Path, src_dir: Path, modules_dir: Path, ts_files: list[Path], tmp: Path) -> tuple[dict[str, str], list[str]]:
    """Everything that belongs into dist/ by its path there, and what the author should know."""
    out = tmp / "dist"
    # Relative names: esbuild takes characters such as quotes out of the names it writes, and folders above can have them.
    done = subprocess.run([esbuild, *(p.relative_to(src_dir).as_posix() for p in ts_files), "--format=esm", "--target=es2022", "--sourcemap=external", "--sources-content=false",
                           "--outbase=.", f"--outdir={out}", "--log-limit=0", "--color=false"], capture_output=True, text=True, encoding="utf8", errors="replace", timeout=60, cwd=src_dir)
    if done.returncode:
        raise SystemExit(f"FAIL: {project_root.name} has scripts that cannot be read:\n{syntax_errors(done.stderr, src_dir) or done.stdout + done.stderr}")
    files = {p.relative_to(out).as_posix(): p.read_text(encoding="utf8").replace("\r\n", "\n") for p in sorted(out.rglob("*.js"))}
    packages, notes = TsPackages.used(files), []
    if packages:
        if any(name.startswith(TsPackages.FOLDER + "/") for name in files):
            raise SystemExit(f"FAIL: src/{TsPackages.FOLDER}/ is where the packages go; use another name")
        files = {name: TsPackages.rewritten(name, text) for name, text in files.items()}
        bundled, notes = TsPackages.bundle(esbuild, project_root, packages, tmp)
        files |= bundled
    # Errors, picking and profiles name the TypeScript through these maps. They hold paths relative to dist/.
    for p in out.rglob("*.js.map"):
        rel = p.relative_to(out)
        data = json.loads(p.read_text(encoding="utf8"))
        source = src_dir / rel.with_suffix("").with_suffix(".ts")
        data["sources"] = [Path(os.path.relpath(source, (modules_dir / rel).parent)).as_posix()]
        files[rel.as_posix()] = json.dumps(data, separators=(",", ":"))
    return files, notes


def built_files(modules_dir: Path) -> dict[str, Path]:
    found = [*modules_dir.rglob("*.js"), *modules_dir.rglob("*.js.map"), modules_dir / TsPackages.FOLDER / TsPackages.LICENSES]
    return {p.relative_to(modules_dir).as_posix(): p for p in found if p.is_file()}


def write(modules_dir: Path, files: dict[str, str]) -> None:
    modules_dir.mkdir(parents=True, exist_ok=True)
    for rel, old in built_files(modules_dir).items():
        if rel not in files:
            old.unlink()
    for rel, content in files.items():
        dst = modules_dir / rel
        if dst.is_file() and dst.read_bytes() == content.encode("utf8"):
            continue
        dst.parent.mkdir(parents=True, exist_ok=True)
        dst.write_text(content, encoding="utf8", newline="\n")


def compare(project_root: Path, modules_dir: Path, files: dict[str, str]) -> None:
    wanted = {rel: text for rel, text in files.items() if not rel.endswith(".map")}  # Maps are not kept in the repository.
    existing = {rel: path for rel, path in built_files(modules_dir).items() if not rel.endswith(".map")}
    if existing.keys() != wanted.keys():
        raise SystemExit(f"FAIL: {modules_dir} file set mismatch: expected {sorted(wanted)}, found {sorted(existing)}")
    for rel, expected in wanted.items():
        if existing[rel].read_text(encoding="utf8").replace("\r\n", "\n") != expected:
            raise SystemExit(f"FAIL: {modules_dir / rel} is out of date; run Tools/BuildTs.py {project_root}")


def default_build(repo: Path, config: str) -> Path:
    """Where haniya is: beside the Tools folder in a development package, or the newest build of the repository."""
    if find_exe(repo, config, "haniya"):
        return repo
    built = [exe for folder in repo.glob("build*") if (exe := find_exe(folder, config, "haniya")) and find_exe(folder, config, "player")]
    if not built:
        raise SystemExit(f"FAIL: no build of haniya in {repo}; name its folder with --build-dir")
    newest = max(built, key=lambda exe: exe.stat().st_mtime)
    return newest.parent.parent if newest.parent.name == config else newest.parent


def main() -> int:
    ap = argparse.ArgumentParser(description="Typecheck and transpile a Haniya v2 TS project.")
    ap.add_argument("project", help="Project directory or project.haniya path")
    ap.add_argument("--build-dir", help="Where haniya was built; found by itself in a development package and in the repository")
    ap.add_argument("--config", default="Release", help="Build configuration")
    ap.add_argument("--ext-dir", action="append", default=[], help="Directory containing compiled extension DLL/SOs")
    ap.add_argument("--dts", help="Use an existing @haniya/engine.d.ts instead of querying engine")
    ap.add_argument("--check", action="store_true", help="Verify dist/ matches src/ without modifying files")
    ap.add_argument("--live", metavar="FOLDER", help="For a running preview: write dist/ before the types are checked, say so in a line of its own, "
                                                     "and keep in this folder what makes the next run faster")
    args = ap.parse_args()

    repo = Path(__file__).resolve().parents[1]
    proj_arg = Path(args.project).resolve()
    manifest_path = proj_arg if proj_arg.is_file() else proj_arg / "project.haniya"
    if not manifest_path.is_file():
        raise SystemExit(f"FAIL: missing manifest {manifest_path}")
    project_root = manifest_path.parent
    manifest = json.loads(manifest_path.read_text(encoding="utf8"))
    if manifest.get("format") != 2:
        raise SystemExit(f"FAIL: {manifest_path} is not format 2")

    src_dir = project_root / "src"
    mod_rel = manifest.get("modulesDir", "dist")
    if not is_safe_rel(mod_rel):
        raise SystemExit(f"FAIL: unsafe modulesDir: {mod_rel}")
    modules_dir = project_root / mod_rel
    ts_files = sorted(p for p in src_dir.rglob("*.ts") if not p.name.endswith(".d.ts"))
    if not ts_files:
        raise SystemExit(f"FAIL: no .ts files under {src_dir}")

    build_dir = (repo / args.build_dir).resolve() if args.build_dir else default_build(repo, args.config)
    ext_dirs = [Path(d).resolve() for d in args.ext_dir] + [
        build_dir / "extensions" / args.config,
        build_dir / "extensions",
        project_root / "Extensions",
    ]

    tsc = find_ts_tool(repo, "tsc", "HANIYA_TSC", required=True)
    esbuild = find_ts_tool(repo, "esbuild", "HANIYA_ESBUILD", required=True)

    live = Path(args.live).resolve() if args.live else None
    if live:  # A preview stops this program when a file changes again, so nothing here may count on being cleaned up.
        shutil.rmtree(live / "work", ignore_errors=True)
        (live / "work").mkdir(parents=True, exist_ok=True)
    with contextlib.nullcontext(live / "work") if live else tempfile.TemporaryDirectory(prefix="haniya-buildts-") as td:
        tmp = Path(td)
        if args.dts:
            dts_file = Path(args.dts).resolve()
        else:
            dts_file = tmp / "haniya.d.ts"
            dts_file.write_text(generate_dts(project_root, manifest, build_dir, args.config, ext_dirs, tmp), encoding="utf8")
        check = start_typecheck(tsc, src_dir, dts_file, tmp, live and live / "types.json")
        try:
            files, notes = transpile(esbuild, project_root, src_dir, modules_dir, ts_files, tmp)
            if live:  # The game goes on with these while the types are still being checked.
                write(modules_dir, files)
                print("BuildTs: transpiled", flush=True)
        except BaseException:
            check.kill()
            check.communicate()
            raise
        wrong, _ = check.communicate(timeout=300)
        if check.returncode:
            raise SystemExit(f"FAIL: tsc --noEmit --strict failed for {project_root.name}:\n{wrong}")
        for note in notes:
            print("NOTE: " + note)
        modules = sum(name.endswith(".js") for name in files)
        if args.check:
            compare(project_root, modules_dir, files)
            print(f"BuildTs --check OK: {project_root.name} ({modules} module(s))")
        else:
            write(modules_dir, files)
            print(f"BuildTs OK: {project_root.name} -> {modules_dir} ({modules} module(s))")
    return 0


if __name__ == "__main__":
    for stream in (sys.stdout, sys.stderr):
        stream.reconfigure(encoding="utf8")  # Messages of the system may hold any letters.
    raise SystemExit(main())
