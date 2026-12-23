"""Shared path, extension binary, and TypeScript toolchain lookup helpers for v2 tools/tests."""
import os
from pathlib import Path
import shutil
import sys


def is_safe_rel(rel: str) -> bool:
    if not isinstance(rel, str) or not rel or len(rel) > 512:
        return False
    if rel.startswith("/") or rel.endswith("/"):
        return False
    if "\0" in rel or "\\" in rel or ":" in rel:
        return False
    for seg in rel.split("/"):
        if not seg or seg in (".", ".."):
            return False
    return True


def find_exe(build_dir: Path, config: str, stem: str) -> Path | None:
    ext = ".exe" if sys.platform == "win32" else ""
    for p in (build_dir / config / f"{stem}{ext}", build_dir / f"{stem}{ext}"):
        if p.is_file():
            return p
    return None


def find_ext_binary(project_root: Path, rel: str, ext_dirs: list[Path]) -> Path | None:
    if not is_safe_rel(rel):
        return None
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
    root_res = project_root.resolve()
    for sfx in suffixes:
        cand = project_root / rel_path.with_suffix(sfx)
        if cand.is_file() and cand.resolve().is_relative_to(root_res):
            return cand
    return None


def find_ts_tool(repo: Path, name: str, env_var: str, required: bool = True) -> str | None:
    override = os.environ.get(env_var)
    if override and Path(override).is_file():
        return str(Path(override).resolve())
    if name == "esbuild":  # The program itself starts much faster than the script around it.
        for folder in sorted((repo / "Tools" / "ts" / "node_modules" / "@esbuild").glob("*")):
            for program in (folder / "esbuild.exe", folder / "bin" / "esbuild"):
                if program.is_file():
                    return str(program)
    suffix = ".cmd" if sys.platform == "win32" else ""
    local = repo / "Tools" / "ts" / "node_modules" / ".bin" / f"{name}{suffix}"
    if local.is_file():
        return str(local)
    found = shutil.which(name)
    if found:
        return found
    if required:
        raise SystemExit(f"FAIL: {name} not found (checked {local} and PATH)")
    return None
