"""Typecheck and transpile a v2 TypeScript project (src/ -> dist/) using local tsc + esbuild."""
import argparse
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile

from V2Common import find_exe, find_ext_binary, find_ts_tool, is_safe_rel


def generate_dts(project_root: Path, manifest: dict,
                 build_dir: Path, config: str, ext_dirs: list[Path], tmp: Path) -> str:
    extensions = manifest.get("extensions") or []
    out_dts = tmp / "dump.d.ts"
    if extensions:
        runtime_tests = find_exe(build_dir, config, "RuntimeTests")
        if not runtime_tests:
            raise SystemExit(f"FAIL: RuntimeTests executable not found in {build_dir} (required for headless extension .d.ts)")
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
        entry_rel = manifest.get("entry", "dist/main.js")
        if is_safe_rel(entry_rel):
            stub_entry = stage / entry_rel
            stub_entry.parent.mkdir(parents=True, exist_ok=True)
            stub_entry.write_text("", encoding="utf8")
        stub_manifest = {
            "format": 2,
            "id": manifest.get("id", "00000000000000000000000000000000"),
            "name": manifest.get("name", "dts_probe"),
            "version": manifest.get("version", "0.1.0"),
            "entry": entry_rel,
            "modulesDir": manifest.get("modulesDir", "dist"),
            "extensions": extensions,
        }
        (stage / "project.haniya").write_text(json.dumps(stub_manifest), encoding="utf8")
        proc = subprocess.run([str(runtime_tests), "--dump-dts", str(stage / "project.haniya"), str(out_dts)],
                              capture_output=True, text=True, timeout=60)
        if proc.returncode != 0:
            raise SystemExit(f"FAIL: RuntimeTests --dump-dts failed:\n{proc.stdout}{proc.stderr}")
        return out_dts.read_text(encoding="utf8")

    script_tests = find_exe(build_dir, config, "ScriptTests")
    if not script_tests:
        raise SystemExit(f"FAIL: ScriptTests executable not found in {build_dir}")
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
    mod_rel = manifest.get("modulesDir", "dist")
    if not is_safe_rel(mod_rel):
        raise SystemExit(f"FAIL: unsafe modulesDir: {mod_rel}")
    modules_dir = project_root / mod_rel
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

    tsc = find_ts_tool(repo, "tsc", "HANIYA_TSC", required=True)
    esbuild = find_ts_tool(repo, "esbuild", "HANIYA_ESBUILD", required=True)

    with tempfile.TemporaryDirectory(prefix="haniya-buildts-") as td:
        tmp = Path(td)
        dts_text = Path(args.dts).read_text(encoding="utf8") if args.dts else generate_dts(
            project_root, manifest, build_dir, args.config, ext_dirs, tmp)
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
            "--sourcemap=external",
            "--sources-content=false",
            f"--outbase={src_dir}",
            f"--outdir={out_tmp}",
        ]
        eb = subprocess.run(cmd, capture_output=True, text=True, timeout=60)
        if eb.returncode != 0:
            raise SystemExit(f"FAIL: esbuild failed for {project_root.name}:\n{eb.stdout}{eb.stderr}")

        emitted = sorted(out_tmp.rglob("*.js"))
        rel_map = {p.relative_to(out_tmp).as_posix(): p.read_text(encoding="utf8").replace("\r\n", "\n") for p in emitted}

        # Errors, picking and profiles name the TypeScript through these maps. They hold paths relative to dist/.
        maps = {}
        for p in out_tmp.rglob("*.js.map"):
            rel = p.relative_to(out_tmp)
            data = json.loads(p.read_text(encoding="utf8"))
            source = src_dir / rel.with_suffix("").with_suffix(".ts")
            data["sources"] = [Path(os.path.relpath(source, (modules_dir / rel).parent)).as_posix()]
            maps[rel.as_posix()] = json.dumps(data, separators=(",", ":"))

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
            for old_js in sorted(modules_dir.rglob("*.js")):
                if old_js.relative_to(modules_dir).as_posix() not in rel_map:
                    old_js.unlink()
            for old_map in sorted(modules_dir.rglob("*.js.map")):
                if old_map.relative_to(modules_dir).as_posix() not in maps:
                    old_map.unlink()
            for rel, content in {**maps, **rel_map}.items():
                dst = modules_dir / rel
                dst.parent.mkdir(parents=True, exist_ok=True)
                dst.write_text(content, encoding="utf8", newline="\n")
            print(f"BuildTs OK: {project_root.name} -> {modules_dir} ({len(rel_map)} module(s))")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
