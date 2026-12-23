// Music that is made up while it plays: the arrow keys make it calmer or wilder at once. Space rings a bell of its own pitch.
import { MeshInstance, Quat, Transform, defineAsset, defineComponent, defineMaterial, defineScene, defineSystem, f32, gen } from "@haniya/engine";
import type { SoundStream } from "@haniya/engine";
import { Band, RATE } from "./synth.js";

export const Bar = defineComponent("game.Bar", { place: f32(), height: f32(0.1) });
const click = defineAsset("click", () => gen.sound({ rate: RATE, samples: Float32Array.from({ length: 2400 }, (_, i) => Math.sin(i * 0.4) * Math.exp(-i / 300) * 0.3) }));

defineScene("stage", (scene) => {
  const box = defineAsset("box", () => gen.box({ width: 0.8, height: 1, depth: 0.8 }));
  const glow = defineMaterial("glow", { baseColor: [0.1, 0.5, 0.9, 1], emissive: [0.02, 0.15, 0.3], roughness: 0.4 });
  for (let i = 0; i < 16; i++) scene.add(`bar${i}`, { mesh: box, material: glow, position: [i - 7.5, 0.05, 0] }).with(Bar, { place: i });
  scene.add("camera", { lens: {}, position: [0, 5, 14], rotation: Quat.fromAxisAngle([1, 0, 0], -0.18) });
  scene.add("sun", { light: { kind: "directional", intensity: 1.5 }, rotation: Quat.fromAxisAngle([1, 0.3, 0], -0.8) });
});

const band = new Band(11);
let stream: SoundStream | undefined, wild = 0.3;
const recent = new Float32Array(16);

defineSystem({
  name: "music",
  run(ctx) {
    if (!stream) {
      ctx.setAtmosphere({ sky: { zenith: [0.03, 0.04, 0.1], horizon: [0.12, 0.08, 0.2], ground: [0.03, 0.02, 0.05] } });
      stream = ctx.createSoundStream({ rate: RATE, channels: 2 });
      ctx.playSound(stream, { bus: "music" });
    }
    const before = wild;
    wild = Math.min(1, Math.max(0, wild + (ctx.action("wilder") - ctx.action("calmer")) * ctx.dt));
    if (Math.floor(before * 10) !== Math.floor(wild * 10)) ctx.playSound(click);
    while (stream.queued < 0.08) {  // A little ahead: what is heard follows the game 80 milliseconds later.
      const samples = band.next(800, wild);
      stream.write(samples);
      recent.copyWithin(0, 1);
      recent[15] = Math.sqrt(samples.reduce((sum, s) => sum + s * s, 0) / samples.length);
    }
    if (ctx.actionPressed("bell")) {
      const pitch = 400 + 500 * ctx.random("bell");
      const samples = Float32Array.from({ length: RATE }, (_, i) => (Math.sin(i / RATE * 6.2832 * pitch) + 0.5 * Math.sin(i / RATE * 6.2832 * pitch * 2.76)) * Math.exp(-i / 9000) * 0.3);
      const bell = ctx.createSound({ rate: RATE, samples });
      ctx.playSound(bell, { gain: 0.8 });
      bell.release();  // It rings on to its end.
    }
    ctx.metric("queued", stream.queued);
    ctx.metric("notes", band.played);
  },
});

defineSystem({
  name: "bars", writes: [Bar, Transform], reads: [MeshInstance], after: ["music"],
  run(ctx) {
    ctx.query([Bar, Transform], (q) => {
      for (let i = 0; i < q.count; i++) {
        const height = (q.Bar.height[i]! += (0.1 + recent[q.Bar.place[i]!]! * 25 - q.Bar.height[i]!) * 0.3);
        q.Transform.scale[i * 3 + 1] = height;
        q.Transform.position[i * 3 + 1] = height / 2;
      }
    });
  },
});
