// A garden that is still there the next day: K saves, L loads, and it loads by itself when the game starts.
import { Canvas, MeshInstance, Quat, Transform, defineAsset, defineComponent, defineMaterial, defineScene, defineSystem, f32, gen, geometry } from "@haniya/engine";
import type { EntityId, FileProblem, Pending, StepContext } from "@haniya/engine";
import { VERSION, readSave } from "./save.js";
import type { Save } from "./save.js";

const FILE = "garden.json";
const flower = defineAsset("flower", () => gen.mesh(geometry.merge([
  geometry.transform(geometry.cylinder({ radiusTop: 0.04, radiusBottom: 0.06, height: 1 }), { position: [0, 0.5, 0] }),
  ...[0, 1, 2, 3, 4].map((i) => geometry.transform(geometry.sphere({ radius: 0.17 }), { position: [Math.cos(i * 1.2566) * 0.2, 1, Math.sin(i * 1.2566) * 0.2] })),
])));
const petal = defineMaterial("petal", { baseColor: [1, 1, 1, 1], roughness: 0.7 });

export const Gardener = defineComponent("game.Gardener", { speed: f32(6) });
export const Flower = defineComponent("game.Flower", { age: f32(), hue: f32() });
const kept = [Transform, MeshInstance, Gardener, Flower];

defineScene("garden", (scene) => {
  scene.add("ground", { mesh: defineAsset("ground", () => gen.box({ width: 24, height: 0.2, depth: 16 })), material: defineMaterial("grass", { baseColor: [0.2, 0.36, 0.16, 1], roughness: 1 }), position: [0, -0.1, 0] });
  scene.add("gardener", { mesh: defineAsset("body", () => gen.mesh(geometry.capsule({ radius: 0.35, height: 0.8 }))), material: defineMaterial("blue", { baseColor: [0.15, 0.3, 0.75, 1] }), position: [0, 0.75, 0] }).with(Gardener);
  scene.add("camera", { lens: { layers: 1 }, position: [0, 13, 13], rotation: Quat.fromAxisAngle([1, 0, 0], -0.8) });
  // A second camera looks at the text only: layer 2, 720 units from bottom to top with 0 in the middle.
  scene.add("interface", { lens: { orthographic: true, height: 720, layers: 2, order: 1 }, position: [0, 0, 10] });
  scene.add("sun", { light: { kind: "directional", intensity: 1, castShadows: true }, rotation: Quat.fromAxisAngle([1, 0.4, 0], -0.9) });
});

let planted = 0, message = "", shown = "", sign: EntityId | undefined;
let reading: Pending<string, FileProblem> | undefined, writing: Pending<void, FileProblem> | undefined;

function tint(hue: number): [number, number, number, number] {
  const part = (shift: number) => 0.55 + 0.45 * Math.cos(6.2832 * (hue + shift));
  return [part(0), part(0.33), part(0.67), 1];
}

defineSystem({
  name: "garden", reads: [Gardener], writes: [Transform, Flower],
  run(ctx) {
    if (ctx.tick === 0n) ctx.setAtmosphere({ sky: { zenith: [0.25, 0.45, 0.8] } });
    const me = ctx.sceneObject("garden", "gardener")!, [x, y, z] = ctx.get(me, Transform)!.position, reach = ctx.get(me, Gardener)!.speed * ctx.dt;
    ctx.set(me, Transform, { position: [x + (ctx.action("right") - ctx.action("left")) * reach, y, z + (ctx.action("down") - ctx.action("up")) * reach] });
    if (ctx.actionPressed("plant")) {
      const e = ctx.spawn(), hue = ctx.random("hue");
      planted++;
      ctx.add(e, Transform, { position: [x, 0, z], scale: [0.1, 0.1, 0.1] });
      ctx.add(e, MeshInstance, { mesh: ctx.mesh(flower), material: ctx.material(petal), tint: tint(hue) });
      ctx.add(e, Flower, { hue });
    }
    ctx.query([Flower, Transform], (q) => {
      for (let i = 0; i < q.count; i++) {
        q.Flower.age[i]! += ctx.dt;
        q.Transform.scale.fill(Math.min(1, 0.1 + q.Flower.age[i]! / 5), i * 3, i * 3 + 3);
      }
    });
  },
});

function load(ctx: StepContext, text: string): string {
  let save: Save;
  try { save = readSave(text); } catch (e) { return `Cannot be loaded: ${(e as Error).message}`; }
  // The tint belongs to the picture of a flower; files that are older than colours have none.
  for (const { components: c } of save.state.entities) if (c["game.Flower"]) c["core.MeshInstance"]!["tint"] = tint(Number(c["game.Flower"]["hue"]));
  const { lost } = ctx.restore(save.state, { replace: [Flower] });
  planted = save.planted;
  return lost.length ? `Loaded, without ${lost.join(", ")}` : "Loaded";
}

defineSystem({
  name: "saves", reads: kept, after: ["garden"],
  run(ctx) {
    if (ctx.actionPressed("save") && !writing) {
      const save: Save = { version: VERSION, planted, state: ctx.capture([Transform, MeshInstance, Flower], kept, { random: true }) };
      const more = ctx.capture([ctx.sceneObject("garden", "gardener")!], kept);
      save.state.entities.push(...more.entities);
      writing = ctx.files.write(FILE, JSON.stringify(save));
    }
    if (ctx.tick === 0n || ctx.actionPressed("load")) reading ??= ctx.files.readText(FILE);

    if (writing && writing.state !== "waiting") {
      message = writing.state === "done" ? "Saved" : writing.error.code === "full" ? "Not saved: the disk is full. The last save is still there." : `Not saved: ${writing.error.message}`;
      writing = undefined;
    }
    if (reading && reading.state !== "waiting") {
      message = reading.state === "done" ? load(ctx, reading.value) : reading.error.code === "missing" ? "A new garden" : `Cannot be read: ${reading.error.message}`;
      reading = undefined;
    }
    if (sign === undefined) {
      sign = ctx.spawn();
      ctx.add(sign, Transform, { position: [24 - 360 * ctx.input.width / ctx.input.height, 320, 0] });
      ctx.add(sign, Canvas, {});
    }
    const text = `${message}\n${planted} planted\nWASD walk   Space plant   K save   L load`;
    if (text !== shown) ctx.setLabel(sign, { text: (shown = text), size: 22, layers: 2 });
  },
});
