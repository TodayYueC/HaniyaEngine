import { MeshInstance, Quat, Transform, defineAsset, defineComponent, defineMaterial, defineScene, defineSystem, f32, gen, geometry } from "@haniya/engine";
import { MakePiece, SIZE, heightAt } from "./terrain.js";
const SEED = 7, SIGHT = 4;
const tree = defineAsset("tree", () => gen.mesh(geometry.merge([
  geometry.transform(geometry.cylinder({ radiusTop: 0.12, radiusBottom: 0.2, height: 1.6 }), { position: [0, 0.8, 0] }),
  geometry.transform(geometry.cylinder({ radiusTop: 0, radiusBottom: 1.3, height: 2.4 }), { position: [0, 2.4, 0] }),
  geometry.transform(geometry.cylinder({ radiusTop: 0, radiusBottom: 0.95, height: 2 }), { position: [0, 3.6, 0] })
])));
const land = defineMaterial("land", { baseColor: [1, 1, 1, 1], roughness: 1 });
const pine = defineMaterial("pine", { baseColor: [0.1, 0.22, 0.13, 1], roughness: 0.9 });
const red = defineMaterial("red", { baseColor: [0.8, 0.15, 0.1, 1], roughness: 0.5 });
const body = defineAsset("body", () => gen.mesh(geometry.capsule({ radius: 0.4, height: 1 })));
const Walker = defineComponent("game.Walker", { speed: f32(12), heading: f32() });
defineScene("start", (scene) => {
  scene.add("walker", { mesh: body, material: red }).with(Walker);
  scene.add("camera", { lens: { far: 400 } });
  scene.add("sun", { light: { kind: "directional", intensity: 1.6, color: [1, 0.93, 0.8], castShadows: true }, rotation: Quat.fromAxisAngle([1, 0.5, 0], -0.8) });
});
const Land = defineComponent("game.Land", { cx: f32(), cz: f32() });
const parts = /* @__PURE__ */ new Map();
defineSystem({
  name: "walk",
  reads: [Walker],
  writes: [Transform, Walker],
  run(ctx) {
    if (ctx.tick === 0n) ctx.setAtmosphere({ sky: { zenith: [0.2, 0.42, 0.75], horizon: [0.75, 0.82, 0.88], ground: [0.4, 0.4, 0.38] }, fog: { color: [0.75, 0.82, 0.88], density: 9e-3 } });
    const walker = ctx.sceneObject("start", "walker");
    const { heading: was, speed } = ctx.get(walker, Walker), at = ctx.get(walker, Transform).position;
    const heading = was + (ctx.action("left") - ctx.action("right")) * 1.6 * ctx.dt, on = ctx.action("forward") - ctx.action("back");
    const x = at[0] - Math.sin(heading) * on * speed * ctx.dt, z = at[2] - Math.cos(heading) * on * speed * ctx.dt;
    const y = heightAt(x, z, SEED) + 0.9;
    ctx.set(walker, Walker, { heading });
    ctx.set(walker, Transform, { position: [x, y, z] });
    const back = [x + Math.sin(heading) * 11, z + Math.cos(heading) * 11];
    const turn = Quat.multiply(Quat.fromAxisAngle([0, 1, 0], heading), Quat.fromAxisAngle([1, 0, 0], -0.25));
    ctx.set(ctx.sceneObject("start", "camera"), Transform, { position: [back[0], Math.max(heightAt(back[0], back[1], SEED) + 1.5, y + 4.5), back[1]], rotation: turn });
  }
});
defineSystem({
  name: "land",
  reads: [Transform],
  after: ["walk"],
  run(ctx) {
    const [x, , z] = ctx.get(ctx.sceneObject("start", "walker"), Transform).position;
    const px = Math.floor(x / SIZE), pz = Math.floor(z / SIZE);
    const wanted = [];
    for (let dz = -SIGHT; dz <= SIGHT; dz++) for (let dx = -SIGHT; dx <= SIGHT; dx++) if (!parts.has(`${px + dx},${pz + dz}`)) wanted.push([dx, dz]);
    wanted.sort((a, b) => Math.hypot(...a) - Math.hypot(...b));
    for (const [dx, dz] of wanted) parts.set(`${px + dx},${pz + dz}`, { waiting: ctx.tasks.run(MakePiece, { cx: px + dx, cz: pz + dz, seed: SEED }), entities: [] });
    let ready = 0;
    for (const [key, part] of parts) {
      const [cx, cz] = key.split(",").map(Number);
      if (Math.max(Math.abs(cx - px), Math.abs(cz - pz)) > SIGHT + 1) {
        part.waiting?.cancel();
        for (const e of part.entities) ctx.destroy(e);
        if (part.mesh !== void 0) ctx.releaseMesh(part.mesh);
        parts.delete(key);
      } else if (part.waiting?.state === "failed") {
        throw new Error(`the land at ${key}: ${part.waiting.error.message}`);
      } else if (part.waiting?.state === "done" && ready < 2) {
        ready++;
        const { positions, normals, colors, indices, trees } = part.waiting.value;
        part.waiting = void 0;
        part.mesh = ctx.createMesh({ positions, normals, colors, indices });
        const add = (mesh, material, place) => {
          const e = ctx.spawn();
          ctx.add(e, Transform, place);
          ctx.add(e, MeshInstance, { mesh, material: ctx.material(material) });
          part.entities.push(e);
          return e;
        };
        ctx.add(add(part.mesh, land, { position: [cx * SIZE, 0, cz * SIZE] }), Land, { cx, cz });
        for (let i = 0; i < trees.length; i += 4) add(ctx.mesh(tree), pine, { position: [trees[i], trees[i + 1], trees[i + 2]], scale: [trees[i + 3], trees[i + 3], trees[i + 3]] });
      }
    }
    ctx.metric("pieces being made", [...parts.values()].filter((p) => p.waiting).length);
  }
});
export {
  Land,
  Walker
};
