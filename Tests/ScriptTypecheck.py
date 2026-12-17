"""M1-B: Verify single-source @haniya/engine .d.ts with real `tsc --noEmit --strict`."""
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile


def find_tsc(root: Path):
    env = os.environ.get("HANIYA_TSC")
    if env and Path(env).is_file():
        return [env]
    local_bin = root / "Tools" / "ts" / "node_modules" / ".bin"
    for name in ("tsc.cmd", "tsc"):
        p = local_bin / name
        if p.is_file():
            return [str(p)]
    found = shutil.which("tsc")
    if found:
        return [found]
    return None


def main():
    root = Path(__file__).resolve().parents[1]
    script_tests = Path(sys.argv[1]).resolve()
    tsc = find_tsc(root)
    if not tsc:
        print("SKIP: tsc not installed (install Tools/ts devDependencies to run typecheck)")
        return 77

    with tempfile.TemporaryDirectory(prefix="haniya-tsc-") as td:
        d = Path(td)
        dts_path = d / "haniya-engine.d.ts"
        subprocess.run([str(script_tests), "--dump-dts", str(dts_path)], check=True, timeout=30)
        assert "declare module \"@haniya/engine\"" in dts_path.read_text(encoding="utf8")

        tsconfig = {
            "compilerOptions": {
                "target": "ES2022",
                "module": "ESNext",
                "moduleResolution": "bundler",
                "strict": True,
                "noEmit": True,
                "skipLibCheck": True,
            },
            "include": ["haniya-engine.d.ts", "check.ts"],
        }
        (d / "tsconfig.json").write_text(json.dumps(tsconfig), encoding="utf8")

        # 1. Valid TypeScript program must pass tsc --noEmit --strict with exit code 0.
        (d / "check.ts").write_text(
            'import { defineComponent, defineSystem, defineAsset, gen, group, f32, vec3, entity, str, NULL_ENTITY, type EntityId, type StepContext } from "@haniya/engine";\n'
            'const Vel = defineComponent("game.Vel", { speed: f32(3), dir: vec3([1, 0, 0]), target: entity(NULL_ENTITY), tag: str("a") });\n'
            'const box = group("g").add("b", gen.box({ width: 1, height: 1, depth: 1 }));\n'
            'defineAsset("a", box, { lifetime: "static", seed: 42n });\n'
            'defineSystem({ name: "game.move", phase: "PreGame", reads: [Vel], writes: [Vel], run(ctx: StepContext) {\n'
            '  const e: EntityId = ctx.spawn({ member: ["x"] });\n'
            '  ctx.add(e, Vel, { speed: 5, dir: [0, 1, 0], target: NULL_ENTITY, tag: "ok" });\n'
            '} });\n',
            encoding="utf8",
        )
        ok_run = subprocess.run([*tsc, "-p", str(d / "tsconfig.json")], capture_output=True, text=True, timeout=60)
        assert ok_run.returncode == 0, f"valid TS failed:\n{ok_run.stdout}\n{ok_run.stderr}"

        # 2. Type errors (raw number as EntityId, wrong field type) must be caught before runtime.
        (d / "check.ts").write_text(
            'import { defineSystem, type EntityId, type StepContext } from "@haniya/engine";\n'
            'defineSystem({ name: "game.bad", run(ctx: StepContext) {\n'
            '  const bad: EntityId = 12345;\n'
            '  ctx.destroy(bad);\n'
            '} });\n',
            encoding="utf8",
        )
        bad_run = subprocess.run([*tsc, "-p", str(d / "tsconfig.json")], capture_output=True, text=True, timeout=60)
        assert bad_run.returncode != 0, "tsc failed to catch raw number assigned to EntityId"
        combined = bad_run.stdout + bad_run.stderr
        assert "check.ts(3," in combined or "check.ts:3:" in combined, combined
        print("ScriptTypecheck: valid TS passed, EntityId number misuse caught at line 3")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
