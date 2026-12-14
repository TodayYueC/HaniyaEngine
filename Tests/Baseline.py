"""Read-only v1 sample checks and reproducible build/test evidence."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import platform
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[1]
SAMPLES = ROOT / "Samples"


def digest(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def first_difference(expected, actual, key="behavior"):
    if isinstance(expected, dict) and isinstance(actual, dict):
        for name in sorted(expected.keys() | actual.keys()):
            if name not in expected or name not in actual:
                return f"{key}.{name}: missing or extra field"
            diff = first_difference(expected[name], actual[name], f"{key}.{name}")
            if diff:
                return diff
    elif expected != actual:
        return f"{key}: expected {expected!r}, got {actual!r}"


def baseline(args, report, work):
    build = args.build.resolve()
    env = dict(os.environ, HANIYA_CONFIG_HOME=str(work / "config"))

    def run(*cmd):
        proc = subprocess.run(cmd, cwd=ROOT, env=env, capture_output=True,
                              encoding="utf-8", errors="replace", timeout=900)
        if proc.returncode:
            raise RuntimeError(f"{cmd[0]} exited {proc.returncode}\n{proc.stdout[-3000:]}\n{proc.stderr[-1000:]}")
        return proc.stdout.strip()

    cache = dict(line.split("=", 1) for line in (build/"CMakeCache.txt").read_text(
        encoding="utf-8").splitlines() if "=" in line and not line.startswith(("#", "//")))
    if Path(cache["CMAKE_HOME_DIRECTORY:INTERNAL"]).resolve() != ROOT:
        raise ValueError("build belongs to another source tree")
    multi = "CMAKE_CONFIGURATION_TYPES:STRING" in cache
    if not multi and cache.get("CMAKE_BUILD_TYPE:STRING") != args.config:
        raise ValueError("configuration mismatch")
    folder = build/args.config if multi else build
    tool = folder/("haniya.exe" if os.name == "nt" else "haniya")
    gpu = cache.get("HANIYA_GRAPHICS_TESTS:BOOL", "OFF").upper() in ("ON","TRUE","YES","1")
    report.update(config=args.config, platform=platform.platform(), python=sys.version,
                  cmake=run("cmake","--version").splitlines()[0],
                  revision=run("git","rev-parse","HEAD"), changes=run("git","status","--short"),
                  generator=cache["CMAKE_GENERATOR:INTERNAL"], binary=digest(tool), graphics=gpu)

    def inputs():
        return {p.relative_to(ROOT).as_posix(): digest(p) for p in sorted(SAMPLES.rglob("*"))
                if p.is_file() and ".haniya" not in p.parts and p.suffix != ".lock"}

    report["inputs"] = inputs()
    ctest = ["ctest","--test-dir",build,"-C",args.config]
    tests = sorted(t["name"] for t in json.loads(run(*ctest,"--show-only=json-v1"))["tests"])
    report["tests"] = tests
    required = {"Scene","Hierarchy","Simulation","Collision","Objectives","Animation","Replay",
                "ScriptState","Rotation","Proposals","Checks","Export","Textures","Models","Audio","Script"}
    if gpu:
        required.update(("Graphics","Panels","RotatedPicking","Culling"))
        if not {"Focus","Feedback"}.intersection(tests):
            raise ValueError("missing circle workflow test")
    if required.difference(tests):
        raise ValueError(f"missing tests: {sorted(required.difference(tests))}")

    def call(*cmd):
        data = json.loads(run(*cmd))
        if not data["ok"]:
            raise ValueError(data)
        return data["result"]

    report["commands"] = call(tool,"describe")["commands"]
    observed = report["behavior"] = {}
    expected = {"Glide.speed61":220,"Glide.end":239,"Switchback.end":429,
                "Switchback.loss":276,"Valley.collected":5,"Switchback.check":[3,13,0,False],
                "Harbor.changes":3}
    for name in ("Switchback","Glide","Valley","Orchard"):
        def replay(suffix="replay", *extra):
            return call(tool,"simulate",SAMPLES/f"{name}.json",SAMPLES/f"{name}.{suffix}.json",*extra)
        game = replay()["game"]
        observed[name] = game["state"]
        expected[name] = "won"
        if name in ("Switchback","Glide"):
            observed[name+".end"] = game["events"][-1]["tick"]
        if name == "Switchback":
            loss = replay("loss")["game"]
            observed["loss"] = loss["state"]
            expected["loss"] = "lost"
            observed["Switchback.loss"] = loss["events"][-1]["tick"]
        if name == "Glide":
            observed["Glide.speed61"] = replay("replay","--tick","61")["metrics"]["speed"]
        if name == "Valley":
            observed["Valley.collected"] = game["collected"]

    harbor = SAMPLES/"Harbor.json"
    review = SAMPLES/"Harbor.review.json"
    observed["Harbor.changes"] = len(call(tool,"session",harbor,review)["changes"])
    for name in (["Switchback","Harbor"] if gpu else ["Switchback"]):
        extra = ["--proposal",review] if name == "Harbor" else []
        result = call(tool,"check",SAMPLES/f"{name}.json",SAMPLES/f"{name}.check.json",*extra)
        observed[name+".check"] = [result[k] for k in ("cases","checks","readbacks","saved")]
    if gpu:
        expected["Harbor.check"] = [2,7,2,False]
        report["profile"] = call(tool,"profile",SAMPLES/"Valley.json","120")
        for key in ("differentColorPixels","differentIdPixels"):
            expected[key] = 0
            observed[key] = report["profile"][key]
    else:
        report["skipped"] = "HANIYA_GRAPHICS_TESTS disabled: GPU, pixel checks and launch"
    if args.expect:
        expected = json.loads(args.expect.read_text(encoding="utf8"))["behavior"]
    diff = first_difference(expected, observed)
    if diff:
        raise ValueError(diff)
    report["ctest"] = run(*ctest,"--no-tests=error","--output-on-failure","-j","2")
    archive = work/"valley.zip"
    flags = ["--replay",SAMPLES/"Valley.replay.json"] if gpu else ["--package-only"]
    export = [sys.executable, ROOT/"Tools/Export.py"]
    result = call(*export,"build",SAMPLES/"Valley.json",archive,"--build-dir",build,
                  "--config",args.config,"--reuse-build",*flags)
    checked = call(*export,"verify",archive)
    if checked["sha256"] != result["sha256"] or result["runtime"] != (
            "smoke and win passed" if gpu else "not run"):
        raise ValueError("export verification mismatch")
    report["archive"] = {k:result[k] for k in ("runtime","sha256","bytes")}
    diff = first_difference(report["inputs"],inputs(),"inputs")
    if diff:
        raise ValueError(diff)


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("build",type=Path)
    parser.add_argument("--config",default="Release")
    parser.add_argument("--expect",type=Path)
    args = parser.parse_args()
    report = {"passed":False}
    try:
        with tempfile.TemporaryDirectory(dir=args.build) as temp:
            baseline(args,report,Path(temp))
        report["passed"] = True
    except Exception as error:
        report["error"] = str(error)
        print(error,file=sys.stderr)
    print(json.dumps(report,sort_keys=True))
    sys.exit(0 if report["passed"] else 1)
