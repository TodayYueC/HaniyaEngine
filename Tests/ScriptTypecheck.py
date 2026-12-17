"""M1-B / Stage 1: Verify single-source @haniya/engine .d.ts with strict `tsc --noEmit` (skipLibCheck=false)."""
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
        dts_text = dts_path.read_text(encoding="utf8")
        assert 'declare module "@haniya/engine"' in dts_text
        assert "[component: string]: any" not in dts_text

        tsconfig = {
            "compilerOptions": {
                "target": "ES2022",
                "module": "ESNext",
                "moduleResolution": "bundler",
                "strict": True,
                "noEmit": True,
                "skipLibCheck": False,
            },
            "include": ["haniya-engine.d.ts", "check.ts"],
        }
        (d / "tsconfig.json").write_text(json.dumps(tsconfig), encoding="utf8")

        def run_case(code: str):
            (d / "check.ts").write_text(code, encoding="utf8")
            return subprocess.run([*tsc, "-p", str(d / "tsconfig.json")], capture_output=True, text=True, timeout=60)

        # 1. Valid TypeScript program must pass tsc --noEmit --strict (skipLibCheck=false) with exit code 0.
        ok_run = run_case(
            'import { defineComponent, defineSystem, defineAsset, gen, group, f32, vec3, entity, str, NULL_ENTITY,\n'
            '  Transform, MeshInstance, Canvas, Light, Lens, type EntityId, type StepContext } from "@haniya/engine";\n'
            'const Vel = defineComponent("game.Vel", { speed: f32(3), dir: vec3([1, 0, 0]), target: entity(NULL_ENTITY), tag: str("a") });\n'
            'const tiles = gen.checker({ width: 16, height: 16, tile: 4 }, { seed: 7n });\n'
            'const box = group("g").add("b", gen.paint(gen.box({ width: 1, height: 1, depth: 1 }), tiles));\n'
            'defineAsset("a", box, { lifetime: "static", seed: 42n });\n'
            'defineSystem({ name: "game.move", phase: "PreGame", reads: [Vel, Transform], writes: [Vel, Transform, MeshInstance, Canvas, Light, Lens], run(ctx: StepContext) {\n'
            '  const e: EntityId = ctx.spawn({ member: ["x"] });\n'
            '  ctx.add(e, Vel, { speed: 5, dir: [0, 1, 0], target: NULL_ENTITY, tag: "ok" });\n'
            '  ctx.add(e, Light, { kind: "point", intensity: 2, range: 8 });\n'
            '  ctx.add(e, Canvas, { layer: 1, order: 2, scissor: [0, 0, 0.5, 1] });\n'
            '  ctx.add(e, Lens, { orthographic: true, height: 10 });\n'
            '  ctx.add(e, MeshInstance, { mesh: ctx.mesh(box.key), material: ctx.material(box.key) });\n'
            '  ctx.set(e, MeshInstance, { tint: [1, 0.5, 0.25, 1] });\n'
            '  ctx.set(e, Canvas, { scissor: null });\n'
            '  ctx.remove(e, Light);\n'
            '  ctx.query([Vel, Transform], (q) => {\n'
            '    for (let i = 0; i < q.count; i++) {\n'
            '      q.Vel.speed[i] += 1;\n'
            '      q.Transform.position[i * 3] += q.Vel.dir[i * 3];\n'
            '      const s: string = q.Vel.tag[i];\n'
            '      if (s.length > 0) ctx.metric("s", q.Vel.speed[i]);\n'
            '    }\n'
            '  });\n'
            '} });\n'
        )
        assert ok_run.returncode == 0, f"valid TS failed:\n{ok_run.stdout}\n{ok_run.stderr}"

        # 2. Negative cases: each must be caught by tsc before runtime.
        negatives = [
            ("raw number as EntityId",
             'import { defineSystem, type EntityId } from "@haniya/engine";\n'
             'defineSystem({ name: "g.bad", run(ctx) {\n  const bad: EntityId = 12345;\n  ctx.destroy(bad);\n} });\n'),
            ("wrong property on Light",
             'import { defineSystem, Light } from "@haniya/engine";\n'
             'defineSystem({ name: "g.bad", run(ctx) { ctx.add(ctx.spawn(), Light, { orthographic: true }); } });\n'),
            ("wrong property on custom component",
             'import { defineComponent, defineSystem, f32 } from "@haniya/engine";\n'
             'const Hero = defineComponent("smoke.Hero", { x: f32(0) });\n'
             'defineSystem({ name: "g.bad", run(ctx) { ctx.add(ctx.spawn(), Hero, { orthographic: true }); } });\n'),
            ("non-existent column in query batch",
             'import { defineComponent, defineSystem, f32 } from "@haniya/engine";\n'
             'const Hero = defineComponent("smoke.Hero", { x: f32(0) });\n'
             'defineSystem({ name: "g.bad", run(ctx) { ctx.query([Hero], (q) => { q.Hero.nonExistent[0] = "oops"; }); } });\n'),
            ("missing required mesh on MeshInstance.add",
             'import { defineSystem, MeshInstance } from "@haniya/engine";\n'
             'defineSystem({ name: "g.bad", run(ctx) { ctx.add(ctx.spawn(), MeshInstance, {}); } });\n'),
        ]
        for label, code in negatives:
            res = run_case(code)
            assert res.returncode != 0, f"tsc failed to reject: {label}\n{res.stdout}\n{res.stderr}"
        print(f"ScriptTypecheck: valid TS + {len(negatives)} negative cases passed (skipLibCheck=False)")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
