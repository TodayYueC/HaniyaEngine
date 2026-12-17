"""Typecheck and transpile a v2 TypeScript project (src/ -> dist/) using local tsc + esbuild."""
import argparse
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile


def find_tool(repo: Path, name: str, env_var: str) -> str:
    override = os.environ.get(env_var)
    if override and Path(override).is_file():
        return override
    suffix = ".cmd" if sys.platform == "win32" else ""
    local = repo / "Tools" / "ts" / "node_modules" / ".bin" / f"{name}{suffix}"
    if local.is_file():
        return str(local)
    found = shutil.which(name)
    if found:
        return found
    raise SystemExit(f"FAIL: {name} not found (checked {local} and PATH)")


def find_exe(repo: Path, build_dir: Path, config: str, stem: str) -> Path | None:
    ext = ".exe" if sys.platform == "win32" else ""
    candidates = [
        build_dir / config / f"{stem}{ext}",
        build_dir / f"{stem}{ext}",
        repo / "build-vk" / config / f"{stem}{ext}",
        repo / "build-c4" / config / f"{stem}{ext}",
    ]
    for p in candidates:
        if p.is_file():
            return p
    return None


def find_ext_binary(project_root: Path, rel: str, ext_dirs: list[Path]) -> Path | None:
    suffixes = (".dll",) if sys.platform == "win32" else (".so", ".dylib")
    rel_path = Path(rel)
    stem = rel_path.name
    for d in ext_dirs:
        if not d.is_dir():
            continue
        for sfx in suffixes:
            for cand in (d / f"{stem}{sfx}", d / f"lib{stem}{sfx}", d / rel_path.with_suffix(sfx)):
                if cand.is_file():
                    return cand
    for sfx in suffixes:
        cand = project_root / rel_path.with_suffix(sfx)
        if cand.is_file():
            return cand
    return None


def generate_dts(repo: Path, project_root: Path, manifest: dict,
                 build_dir: Path, config: str, ext_dirs: list[Path], tmp: Path) -> str:
    extensions = manifest.get("extensions") or []
    if extensions:
        haniya = find_exe(repo, build_dir, config, "haniya")
        if not haniya:
            raise SystemExit(f"FAIL: haniya executable required to generate .d.ts with extensions (build-dir={build_dir})")
        stage = tmp / "dts_stage"
        (stage / "dist").mkdir(parents=True)
        (stage / "dist" / "main.js").write_text("", encoding="utf8")
        for rel in extensions:
            src_bin = find_ext_binary(project_root, rel, ext_dirs)
            if not src_bin:
                raise SystemExit(f"FAIL: compiled extension '{rel}' not found in {[str(d) for d in ext_dirs]}")
            dst = stage / Path(rel).with_suffix(src_bin.suffix)
            dst.parent.mkdir(parents=True, exist_ok=True)
            shutil.copy2(src_bin, dst)
        stub_manifest = {
            "format": 2,
            "id": manifest.get("id", "00000000000000000000000000000000"),
            "name": manifest.get("name", "dts_probe"),
            "version": manifest.get("version", "0.1.0"),
            "entry": "dist/main.js",
            "modulesDir": "dist",
            "extensions": extensions,
        }
        (stage / "project.haniya").write_text(json.dumps(stub_manifest), encoding="utf8")
        req = tmp / "dts_req.json"
        req.write_text(json.dumps({"ops": [{"op": "dts"}]}), encoding="utf8")
        proc = subprocess.run([str(haniya), "v2", str(stage / "project.haniya"), str(req)],
                              capture_output=True, text=True, timeout=60)
        if proc.returncode != 0:
            raise SystemExit(f"FAIL: haniya v2 dts failed:\n{proc.stdout}\n{proc.stderr}")
        resp = json.loads(proc.stdout)
        if not resp.get("ok"):
            raise SystemExit(f"FAIL: haniya v2 dts error: {resp}")
        return resp["result"]["results"][0]["dts"]

    script_tests = find_exe(repo, build_dir, config, "ScriptTests")
    if not script_tests:
        raise SystemExit(f"FAIL: ScriptTests executable not found in {build_dir}")
    out_dts = tmp / "dump.d.ts"
    proc = subprocess.run([str(script_tests), "--dump-dts", str(out_dts)], capture_output=True, text=True, timeout=60)
    if proc.returncode != 0:
        raise SystemExit(f"FAIL: ScriptTests --dump-dts failed:\n{proc.stderr}")
    return out_dts.read_text(encoding="utf8")


def main() -> int:
    ap = argparse.ArgumentParser(description="Typecheck and transpile a Haniya v2 TS project.")
    ap.add_argument("project", help="Project directory or project.haniya path")
    ap.add_argument("--build-dir", default="build-vk", help="CMake build directory")
    ap.add_argument("--config", default="Release", help="Build configuration")
    ap.add_argument("--ext-dir", action="append", default=[], help="Directory containing compiled extension DLL/SOs")
    ap.add_argument("--dts", help="Use an existing @haniya/engine.d.ts instead of querying engine")
    ap.add_argument("--check", action="store_true", help="Verify dist/ matches src/ without modifying files")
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
    modules_dir = project_root / manifest.get("modulesDir", "dist")
    ts_files = sorted(p for p in src_dir.rglob("*.ts") if not p.name.endswith(".d.ts"))
    if not ts_files:
        raise SystemExit(f"FAIL: no .ts files under {src_dir}")

    build_dir = Path(args.build_dir)
    if not build_dir.is_absolute():
        build_dir = (repo / build_dir).resolve()
    ext_dirs = [Path(d).resolve() for d in args.ext_dir] + [
        build_dir / "extensions" / args.config,
        build_dir / "extensions",
        project_root / "Extensions",
    ]

    tsc = find_tool(repo, "tsc", "HANIYA_TSC")
    esbuild = find_tool(repo, "esbuild", "HANIYA_ESBUILD")

    with tempfile.TemporaryDirectory(prefix="haniya-buildts-") as td:
        tmp = Path(td)
        dts_text = Path(args.dts).read_text(encoding="utf8") if args.dts else generate_dts(
            repo, project_root, manifest, build_dir, args.config, ext_dirs, tmp)
        dts_file = tmp / "haniya.d.ts"
        dts_file.write_text(dts_text, encoding="utf8")

        tsconfig = {
            "compilerOptions": {
                "target": "ES2022",
                "module": "ESNext",
                "moduleResolution": "bundler",
                "strict": True,
                "skipLibCheck": False,
                "noEmit": True,
                "types": [],
                "baseUrl": str(tmp),
                "paths": {"@haniya/engine": [str(dts_file)]},
            },
            "include": [f"{src_dir.as_posix()}/**/*.ts"],
        }
        tsconfig_path = tmp / "tsconfig.json"
        tsconfig_path.write_text(json.dumps(tsconfig, indent=2), encoding="utf8")

        tc = subprocess.run([tsc, "-p", str(tsconfig_path)], capture_output=True, text=True, timeout=60)
        if tc.returncode != 0:
            raise SystemExit(f"FAIL: tsc --noEmit --strict failed for {project_root.name}:\n{tc.stdout}{tc.stderr}")

        out_tmp = tmp / "dist"
        cmd = [
            esbuild,
            *[str(p) for p in ts_files],
            "--format=esm",
            "--target=es2022",
            f"--outbase={src_dir}",
            f"--outdir={out_tmp}",
        ]
        eb = subprocess.run(cmd, capture_output=True, text=True, timeout=60)
        if eb.returncode != 0:
            raise SystemExit(f"FAIL: esbuild failed for {project_root.name}:\n{eb.stdout}{eb.stderr}")

        emitted = sorted(out_tmp.rglob("*.js"))
        rel_map = {p.relative_to(out_tmp).as_posix(): p.read_text(encoding="utf8").replace("\r\n", "\n") for p in emitted}

        if args.check:
            existing = sorted(modules_dir.rglob("*.js")) if modules_dir.is_dir() else []
            existing_rel = {p.relative_to(modules_dir).as_posix() for p in existing}
            if existing_rel != set(rel_map.keys()):
                raise SystemExit(f"FAIL: {modules_dir} file set mismatch: expected {sorted(rel_map)}, found {sorted(existing_rel)}")
            for rel, expected in rel_map.items():
                actual = (modules_dir / rel).read_text(encoding="utf8").replace("\r\n", "\n")
                if actual != expected:
                    raise SystemExit(f"FAIL: {modules_dir / rel} is out of date; run Tools/BuildTs.py {project_root}")
            print(f"BuildTs --check OK: {project_root.name} ({len(rel_map)} module(s))")
        else:
            modules_dir.mkdir(parents=True, exist_ok=True)
            for rel, content in rel_map.items():
                dst = modules_dir / rel
                dst.parent.mkdir(parents=True, exist_ok=True)
                dst.write_text(content, encoding="utf8", newline="\n")
            print(f"BuildTs OK: {project_root.name} -> {modules_dir} ({len(rel_map)} module(s))")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
