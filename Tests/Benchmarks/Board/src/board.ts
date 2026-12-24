// A 2D world of 160 x 90 tiles with 3000 things that move: E01 shows it with pictures drawn by code, imported, and mixed.
import { CanvasTexture, Lens, SeededRng, Transform, defineAsset, defineComponent, defineMaterial, defineScene, defineSystem, f32, gen, geometry, vec2, type ContentNode } from "@haniya/engine";

const draw = (key: string, size: number, paint: (c: CanvasTexture, rng: SeededRng) => void) => () => defineAsset(key, () => {
  const c = new CanvasTexture(size, size);
  paint(c, new SeededRng(key));
  return gen.image(c);
});
const speckled = (from: string, tones: readonly string[]) => (c: CanvasTexture, rng: SeededRng) => {
  c.fillStyle = from;
  c.fillRect(0, 0, 128, 128);
  for (let i = 0; i < 90; i++) {
    c.fillStyle = rng.pick(tones);
    c.beginPath();
    c.arc(rng.float(0, 128), rng.float(0, 128), rng.float(1, 6), 0, 7);
    c.fill();
  }
};
const creature = (body: string, eye: string) => (c: CanvasTexture) => {
  c.fillStyle = "rgba(0,0,0,0.25)";
  c.beginPath(); c.ellipse(64, 112, 40, 9, 0, 0, 7); c.fill();
  c.fillStyle = body;
  c.beginPath(); c.roundRect(22, 26, 84, 82, 38); c.fill();
  c.fillStyle = "#fff";
  c.beginPath(); c.arc(48, 60, 13, 0, 7); c.arc(80, 60, 13, 0, 7); c.fill();
  c.fillStyle = eye;
  c.beginPath(); c.arc(50, 62, 6, 0, 7); c.arc(82, 62, 6, 0, 7); c.fill();
};
/** What draws every picture, by the name its file has. */
export const pictures: Record<string, () => ContentNode> = {
  grass: draw("grass", 128, speckled("#4f8a3c", ["#5f9c46", "#437a34", "#6fae52"])), sand: draw("sand", 128, speckled("#d9bf83", ["#e6cf98", "#c9ad70"])),
  water: draw("water", 128, speckled("#2f78a8", ["#3b88b8", "#2a6c98"])), stone: draw("stone", 128, speckled("#7d7f86", ["#8d9098", "#6d6f76"])),
  red: draw("red", 128, creature("#d9534a", "#40100c")), blue: draw("blue", 128, creature("#4a7fd9", "#0c1c40")),
  gold: draw("gold", 128, creature("#e0a93a", "#402c0c")), violet: draw("violet", 128, creature("#9460c9", "#200c40")),
};
const square = defineAsset("square", () => gen.mesh(geometry.transform(geometry.plane({ width: 1, depth: 1 }), { rotation: [Math.SQRT1_2, 0, 0, Math.SQRT1_2] })));
const Walker = defineComponent("board.Walker", { speed: vec2(), phase: f32() });

export function board(of: (name: string) => ContentNode): void {
  const ground = ["water", "sand", "grass", "stone"].map(name => defineMaterial(`${name}.paint`, { baseTexture: of(name), unlit: true }));
  const beings = ["red", "blue", "gold", "violet"].map(name => defineMaterial(`${name}.paint`, { baseTexture: of(name), unlit: true, alpha: "blend" }));
  defineScene("board", scene => {
    scene.add("camera", { lens: { orthographic: true, height: 45 }, position: [0, 0, 50] });
    const tiles = scene.add("tiles"), rng = new SeededRng("board");
    for (let y = 0; y < 90; y++) for (let x = 0; x < 160; x++) {
      const high = Math.sin(x * 0.11) + Math.cos(y * 0.17 + x * 0.03) + Math.sin((x + y) * 0.07);
      tiles.add(`${x}.${y}`, { mesh: square, material: ground[high < -0.9 ? 0 : high < -0.5 ? 1 : high < 1.4 ? 2 : 3], position: [x - 79.5, y - 44.5, 0] });
    }
    for (let i = 0; i < 3000; i++)
      scene.add(`being${i}`, { mesh: square, material: beings[i % 4], position: [rng.float(-79, 79), rng.float(-44, 44), 1 + i * 0.001], scale: 1.4 })
        .with(Walker, { speed: [rng.float(-2, 2), rng.float(-2, 2)], phase: rng.float(0, 6) });
  });
}

defineSystem({
  name: "board.walk", reads: [Walker, Lens], writes: [Transform],
  run(ctx) {
    const t = Number(ctx.tick) / 60;
    ctx.query([Walker, Transform], q => {
      const at = q.Transform.position, v = q.Walker.speed, phase = q.Walker.phase;
      for (let i = 0; i < q.count; i++) {
        at[i * 3] += v[i * 2] * Math.cos(t * 0.5 + phase[i]) * ctx.dt;
        at[i * 3 + 1] += v[i * 2 + 1] * Math.sin(t * 0.4 + phase[i]) * ctx.dt;
      }
    });
    ctx.query([Lens, Transform], q => { q.Transform.position[0] = Math.sin(t * 0.2) * 35; q.Transform.position[1] = Math.cos(t * 0.15) * 20; });
  },
});
