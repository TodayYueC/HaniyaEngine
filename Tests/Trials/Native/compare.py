"""Runs scripts interpreted and compiled and compares what they print.
   compare.py host.exe work-folder quickjs-source [--stress n] [--quick] script.js..."""
import os, pathlib, shutil, subprocess, sys, time

root = pathlib.Path(__file__).resolve().parents[3]
VARS = "C:/Program Files/Microsoft Visual Studio/2022/Community/VC/Auxiliary/Build/vcvars64.bat"


def environment():
    if os.name != "nt" or "INCLUDE" in os.environ: return dict(os.environ)
    text = subprocess.run(f'"{VARS}" >nul 2>nul && set', shell=True, capture_output=True, encoding="mbcs").stdout
    return dict(l.split("=", 1) for l in text.splitlines() if "=" in l)


def compile_c(folder, out, quickjs, env, stress=0, quick=False):
    extra = [f"-DHN_STRESS={stress}"] if stress else []
    include = [f"-I{quickjs}", f"-I{root / 'Engine/Script/Native'}"]
    files = [f.name for f in sorted(folder.glob("scripts*.c"))]
    if os.name == "nt":
        line = ["cl", "/nologo", "/Od" if quick else "/O2", "/MP", "/d2ReducedOptimizeHugeFunctions", "/LD", "/MT", "/std:c11", "/utf-8", *extra, *include, *files, f"/Fe{out}"]
    else:
        line = ["cc", "-O0" if quick else "-O2", "-ffp-contract=off", "-shared", "-fPIC", "-std=c11", *extra, *include, *files, "-o", str(out), "-lm"]
    r = subprocess.run(line, capture_output=True, encoding="mbcs" if os.name == "nt" else "utf8", env=env, shell=os.name == "nt", cwd=folder)
    return "" if r.returncode == 0 else "\n".join(l for l in (r.stdout + r.stderr).splitlines() if "error" in l)[:600]


def run(args, cwd):
    try:
        r = subprocess.run([str(a) for a in args], capture_output=True, timeout=120, cwd=cwd)
        return r.returncode, r.stdout.decode("utf8", "replace"), r.stderr.decode("utf8", "replace")
    except subprocess.TimeoutExpired:
        return "timeout", "", ""


def main():
    host, folder, quickjs, *rest = sys.argv[1:]
    stress, quick = 0, False
    if rest[0] == "--stress": stress, rest = int(rest[1]), rest[2:]
    if rest[0] == "--quick": quick, rest = True, rest[1:]
    folder, env, bad = pathlib.Path(folder), environment(), 0
    folder.mkdir(parents=True, exist_ok=True)
    for script in map(pathlib.Path, rest):
        cwd, name = script.parent, script.name
        plain = run([host, name], cwd)
        code = folder / script.stem
        image = code / ("scripts.dll" if os.name == "nt" else "scripts.so")
        shutil.rmtree(code, ignore_errors=True)
        made = run([host, name, "--emit", code], cwd)
        if not code.exists():
            print(f"{name}: interpreted {plain[0]}, not translated {made[0]} {made[1][:200]}")
            bad += made[0] not in (0, 1)
            continue
        began = time.time()
        problem = compile_c(code, image, quickjs, env, stress, quick)
        if problem:
            bad += 1
            print(f"{name}: DOES NOT COMPILE {problem}")
            continue
        took = time.time() - began
        native = run([host, name, "--with", image], cwd)
        same = native[:2] == plain[:2]
        bad += not same
        print(f"{name}: {'same' if same else 'DIFFERENT'} ({plain[0]}) {len(made[2].splitlines())} interpreted, {took:.1f} s; {native[2].strip()[-90:]}")
        if not same:
            a, b = plain[1].splitlines(), native[1].splitlines()
            at = next((i for i, (x, y) in enumerate(zip(a, b)) if x != y), min(len(a), len(b)))
            print(f"  line {at + 1}\n  interpreted ({plain[0]}, {len(a)} lines):", *a[max(0, at - 1):at + 2], sep="\n    ")
            print(f"  compiled ({native[0]}, {len(b)} lines):", *b[max(0, at - 1):at + 2], native[2][-300:], sep="\n    ")
        elif plain[0]: print("  both:", plain[1][:300].replace("\n", " | "))
    print("different or broken:", bad)
    return bad > 0


sys.exit(main())
