"""npm packages in a v2 project: what the game imports of them becomes modules of the game below dist/npm/.

Works on what esbuild wrote for each file of src/, where every import is one line of a known form."""
import json
import os
from pathlib import Path
import re
import shutil
import subprocess

FOLDER = "npm"
LICENSES = "licenses.txt"
ENGINE = "@haniya/engine"
WHOLE = "__whole"
# import a, { b as c } from "x";   import * as d from "x";   import "x";   export { e } from "x";   export * from "x";
IMPORT = re.compile(r'^(?P<head>(?:import|export)\b(?P<what>[^"\';]*?)(?:\bfrom )?)"(?P<name>[^"]+)";$', re.M)
NODE = set("assert async_hooks buffer child_process cluster console crypto dgram diagnostics_channel dns events fs http http2 https inspector module net os path "
           "perf_hooks process punycode querystring readline repl stream string_decoder timers tls trace_events tty url util v8 vm wasi worker_threads zlib".split())


def is_package(name: str) -> bool:
    return name != ENGINE and not name.startswith((".", "/"))


def used(modules: dict[str, str]) -> dict[str, dict[str, set[str]]]:
    """By package: which of its names the game uses ("*" for all of them, WHOLE for one object with all), and the modules that do."""
    out: dict[str, dict[str, set[str]]] = {}
    for module, text in modules.items():
        for found in IMPORT.finditer(text):
            if not is_package(found["name"]):
                continue
            entry = out.setdefault(found["name"], {"names": set(), "from": set()})
            entry["from"].add(module)
            what = found["what"].strip()
            braces = re.search(r"\{(.*)\}", what)
            if "*" in what:
                entry["names"].add(WHOLE if "* as " in what else "*")
            if braces:
                entry["names"] |= {part.split(" as ")[0].strip() for part in braces[1].split(",") if part.strip()}
            if found["head"].startswith("import") and re.match(r"[\w$]+", what):
                entry["names"].add("default")
    return out


def file_of(name: str) -> str:
    return re.sub(r"[^\w@./-]", "_", name).removesuffix(".js") + ".js"


def rewritten(module: str, text: str) -> str:
    """The same module, importing dist/npm/ instead of packages. Lines stay where they are."""
    up = "../" * module.count("/") or "./"
    def change(m: re.Match) -> str:
        if not is_package(m["name"]):
            return m[0]
        # What an old module exports is known only when it runs, so all of it comes as one object.
        head = re.sub(r"\* as ([\w$]+)", rf"{{ {WHOLE} as \1 }}", m["head"])
        return f'{head}"{up}{FOLDER}/{file_of(m["name"])}";'
    return IMPORT.sub(change, text)


def explain(errors: str, project: Path) -> str:
    """What esbuild says, for someone who writes a game."""
    out = []
    for block in re.split(r"\n(?=\S*\s*\[ERROR\])|(?<=\n)(?=X \[ERROR\]|✘ \[ERROR\])", errors.strip()):
        missing = re.search(r'Could not resolve "([^"]+)"', block)
        place = re.search(r"^\s+(\S.*?):(\d+):(\d+):$", block, re.M)
        if not missing:
            out.append(block.strip())
            continue
        name = missing[1].removeprefix("node:")
        owner = re.search(r"node_modules[/\\]((?:@[^/\\]+[/\\])?[^/\\]+)", place[1]) if place else None
        if name.split("/")[0] in NODE:
            out.append(f'the package {owner[1] if owner else "of the game"} needs "{name}", which only exists in Node.js; a game can use packages that only calculate')
        elif owner:
            out.append(f'the package {owner[1].replace(os.sep, "/")} needs the package "{name}", which is not installed; run: npm install (in {project})')
        else:
            out.append(f'the package "{name}" is not installed; run: npm install {name} (in {project})')
    return "\n".join(dict.fromkeys(line for line in out if line))


def licenses(folders: list[Path]) -> tuple[str, list[str]]:
    """The text that has to come with the game, and the packages that say nothing about their license."""
    parts, silent = [], []
    for folder in folders:
        about = json.loads((folder / "package.json").read_text(encoding="utf8"))
        kind = about.get("license") or about.get("licenses") or ""
        if isinstance(kind, dict):
            kind = [kind]
        if isinstance(kind, list):
            kind = " or ".join(k.get("type", "") if isinstance(k, dict) else str(k) for k in kind)
        texts = sorted(p for p in folder.iterdir() if p.is_file() and re.match(r"(licen[cs]e|copying|notice)", p.name, re.I))
        label = f'{about.get("name", folder.name)} {about.get("version", "")}'.strip()
        if not kind and not texts:
            silent.append(label)
        author = about.get("author") or ""
        author = author.get("name", "") if isinstance(author, dict) else author
        head = "\n".join(line for line in (label, f"License: {kind or 'not stated'}", f"Author: {author}" if author else "", about.get("homepage") or "") if line)
        parts.append("\n\n".join([head, *(p.read_text(encoding="utf8", errors="replace").replace("\r\n", "\n").strip() for p in texts)]))
    return ("\n\n" + "-" * 80 + "\n\n").join(parts) + "\n", silent


def bundle(esbuild: str, project: Path, packages: dict[str, dict[str, set[str]]], tmp: Path) -> tuple[dict[str, str], list[str]]:
    """The modules of dist/npm/ by their path in dist/, and what the author should know."""
    # Below the project, because packages are looked for from there and the results name these files.
    stubs = project / ".haniya" / "packages"
    try:
        return bundle_from(stubs, esbuild, project, packages, tmp)
    finally:
        shutil.rmtree(stubs, ignore_errors=True)
        if stubs.parent.is_dir() and not any(stubs.parent.iterdir()):
            stubs.parent.rmdir()


def bundle_from(stubs: Path, esbuild: str, project: Path, packages: dict[str, dict[str, set[str]]], tmp: Path) -> tuple[dict[str, str], list[str]]:
    entries, out = [], tmp / "bundled"
    for name, use in sorted(packages.items()):
        stub = stubs / file_of(name)
        stub.parent.mkdir(parents=True, exist_ok=True)
        names = sorted(use["names"] - {"*", WHOLE})
        lines = [f"export * from {json.dumps(name)};"] if "*" in use["names"] else []
        if WHOLE in use["names"]:
            lines.append(f"import * as {WHOLE} from {json.dumps(name)};\nexport {{ {WHOLE} }};")
        if names:
            lines.append(f"export {{ {', '.join(names)} }} from {json.dumps(name)};")
        stub.write_text("\n".join(lines or [f"import {json.dumps(name)};"]) + "\n", encoding="utf8", newline="\n")
        entries.append(stub.relative_to(project).as_posix())
    meta = tmp / "packages.json"
    done = subprocess.run([esbuild, *entries, "--bundle", "--splitting", "--format=esm", "--target=es2022", "--platform=neutral", "--main-fields=module,main",
                           "--conditions=module,import,default", '--define:process.env.NODE_ENV="production"', f"--external:{ENGINE}", "--legal-comments=inline",
                           f"--outbase={stubs.relative_to(project).as_posix()}", f"--outdir={out}", f"--metafile={meta}", "--log-limit=0", "--color=false"],
                          capture_output=True, text=True, encoding="utf8", errors="replace", timeout=120, cwd=project)
    if done.returncode:
        raise SystemExit("FAIL: " + explain(done.stderr, project))
    about, folders = json.loads(meta.read_text(encoding="utf8")), set()
    for made in about["outputs"].values():
        name = next((name for name in packages if made.get("entryPoint", "").endswith("/packages/" + file_of(name))), None)
        if name and "*" in packages[name]["names"] and not made["exports"]:
            raise SystemExit(f'FAIL: export * from "{name}" in {", ".join(sorted(packages[name]["from"]))} gives nothing: the package is an old module, '
                             "whose names are known only when it runs; write the names, export { a, b } from it")
    for path in about["inputs"]:
        found = re.match(r"(.*node_modules/(?:@[^/]+/)?[^/]+)/", path.replace("\\", "/"))
        if found:
            folders.add((project / found[1]).resolve())
    text, silent = licenses(sorted(folders, key=lambda p: p.name))
    files = {f"{FOLDER}/{p.relative_to(out).as_posix()}": p.read_text(encoding="utf8").replace("\r\n", "\n") for p in sorted(out.rglob("*.js"))}
    files[f"{FOLDER}/{LICENSES}"] = text
    return files, [f"{name} does not state a license; ask its author before the game is published" for name in silent]
