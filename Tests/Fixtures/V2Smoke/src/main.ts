import {
  defineComponent, defineSystem, f32,
  Transform, MeshInstance, Canvas, Lens,
  type StepContext,
} from "@haniya/engine";

const Hero = defineComponent("smoke.Hero", { x: f32(-80) });
let initialized = false;

defineSystem({
  name: "smoke.setup",
  phase: "Begin",
  writes: [Transform, MeshInstance, Canvas, Lens, Hero],
  run(ctx: StepContext) {
    if (initialized) return;
    initialized = true;

    const cam = ctx.spawn({ member: ["camera"] });
    ctx.setTransform(cam, { position: [0, 0, 10] });
    ctx.add(cam, Lens, { orthographic: true, height: 180, near: 0.1, far: 100 });

    const quad40 = ctx.createMesh({
      name: "hero_quad",
      positions: new Float32Array([-20, -20, 0, 20, -20, 0, 20, 20, 0, -20, 20, 0]),
      normals: new Float32Array([0, 0, 1, 0, 0, 1, 0, 0, 1, 0, 0, 1]),
      indices: new Uint32Array([0, 1, 2, 0, 2, 3]),
    });
    const wideQuad = ctx.createMesh({
      name: "clipped_quad",
      positions: new Float32Array([-80, -20, 0, 80, -20, 0, 80, 20, 0, -80, 20, 0]),
      normals: new Float32Array([0, 0, 1, 0, 0, 1, 0, 0, 1, 0, 0, 1]),
      indices: new Uint32Array([0, 1, 2, 0, 2, 3]),
    });
    const heroMat = ctx.createMaterial({ name: "hero_mat", baseColor: [0.2, 0.85, 0.75, 1.0], unlit: true });
    const clipMat = ctx.createMaterial({ name: "clip_mat", baseColor: [0.95, 0.45, 0.25, 1.0], unlit: true });

    const hero = ctx.spawn({ member: ["hero"] });
    ctx.setTransform(hero, { position: [-80, 0, 0] });
    ctx.add(hero, Hero, { x: -80 });
    ctx.add(hero, Canvas, { layer: 0, order: 1 });
    ctx.add(hero, MeshInstance, { mesh: quad40, material: heroMat, castShadows: false });

    const clipped = ctx.spawn({ member: ["clipped"] });
    ctx.setTransform(clipped, { position: [0, 50, 0] });
    ctx.add(clipped, Canvas, { layer: 0, order: 2, scissor: [0.0, 0.0, 0.5, 1.0] });
    ctx.add(clipped, MeshInstance, { mesh: wideQuad, material: clipMat, castShadows: false });

    const label = ctx.spawn({ member: ["hud", "title"] });
    ctx.setTransform(label, { position: [-140, -60, 0] });
    ctx.add(label, Canvas, { layer: 1, order: 1 });
    ctx.setLabel(label, { text: "V2 OK", size: 16, color: [1, 1, 1, 1], pickable: false });
    const tm = ctx.measureText("V2 OK", { size: 16 });
    ctx.metric("textWidth", tm.width);
  },
});

defineSystem({
  name: "smoke.move",
  phase: "PreGame",
  reads: [Hero, Transform],
  writes: [Hero, Transform],
  run(ctx: StepContext) {
    const moveRight = ctx.input.keyDown(7) || ctx.input.keyDown(79);
    ctx.query([Hero, Transform], (q) => {
      for (let i = 0; i < q.count; i++) {
        if (moveRight) q.Hero.x[i] += 10;
        q.Transform.position[i * 3] = q.Hero.x[i];
        ctx.metric("heroX", q.Hero.x[i]);
      }
    });
    if (ctx.action("ping") > 0) {
      ctx.playSound("ping", { gain: 0.5, pan: 0.0 });
    }
    ctx.metric("winW", ctx.input.width);
    ctx.metric("winH", ctx.input.height);
  },
});
