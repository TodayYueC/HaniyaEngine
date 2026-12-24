import { Lens, Quat, Transform, defineSystem, type StaticObject } from "@haniya/engine";

/** The same light and the same way of the camera for all three. */
export function addView(scene: StaticObject): void {
  scene.add("sun", { light: { kind: "directional", color: [1, 0.93, 0.82], intensity: 3, castShadows: true }, rotation: Quat.fromEuler(-0.85, 0.7, 0) });
  scene.add("camera", { lens: { fovY: 1, far: 700 }, position: [0, 30, 100] });
}

defineSystem({
  name: "bench.camera", writes: [Transform], reads: [Lens],
  run(ctx) {
    if (ctx.tick === 0n) {
      ctx.setAtmosphere({ fog: { color: [0.6, 0.7, 0.8], density: 0.0012 } });
    }
    const t = Number(ctx.tick) / 60;
    ctx.query([Transform, Lens], q => {
      const yaw = t * 0.12;
      q.Transform.position.set([Math.sin(yaw) * 95, 26 + Math.sin(t * 0.3) * 18, Math.cos(yaw) * 125]);
      q.Transform.rotation.set(Quat.fromEuler(-0.22, yaw, 0));
    });
  },
});
