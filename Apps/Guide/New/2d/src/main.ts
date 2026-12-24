import { CanvasTexture, Transform, defineAsset, defineComponent, defineMaterial, defineScene, defineSystem, f32, gen, geometry, i32 } from "@haniya/engine";

// The camera shows 360 units from bottom to top, so a unit is a pixel of a small screen. y points up.
const HALF_WIDTH = 300, FLOOR = -150, REACH = 34;

// Pictures. haniya build draws them once; the game that players get only loads them.
const picture = (key: string, draw: (c: CanvasTexture) => void) => defineAsset(key, () => {
  const canvas = new CanvasTexture(128, 128);
  draw(canvas);
  return gen.image(canvas);
});
const starPicture = picture("star picture", c => {
  c.beginPath();
  for (let i = 0; i < 10; i++) {
    const radius = i % 2 ? 26 : 58, angle = i * Math.PI / 5 - Math.PI / 2;
    c.lineTo(64 + Math.cos(angle) * radius, 64 + Math.sin(angle) * radius);
  }
  c.closePath();
  c.fillStyle = "#ffd34d";
  c.fill();
});
const basketPicture = picture("basket picture", c => {
  c.beginPath();
  c.roundRect(8, 40, 112, 72, [8, 8, 36, 36]);
  c.fillStyle = "#b5713c";
  c.fill();
  c.fillStyle = "#e09a5a";
  c.fillRect(4, 32, 120, 18);
});

const nightPicture = picture("night picture", c => {
  const night = c.createLinearGradient(0, 0, 0, 128);
  night.addColorStop(0, "#0b1030");
  night.addColorStop(1, "#4a3a78");
  c.fillStyle = night;
  c.fillRect(0, 0, 128, 128);
});

const square = defineAsset("square", () => gen.mesh(geometry.transform(geometry.plane({ width: 1, depth: 1 }), { rotation: [Math.SQRT1_2, 0, 0, Math.SQRT1_2] })));
const starPaint = defineMaterial("star", { baseTexture: starPicture, unlit: true, alpha: "blend" });
const basketPaint = defineMaterial("basket", { baseTexture: basketPicture, unlit: true, alpha: "blend" });

const nightPaint = defineMaterial("night", { baseTexture: nightPicture, unlit: true });

const Basket = defineComponent("game.Basket", { score: i32(0) });
const Star = defineComponent("game.Star", { fall: f32(90) });

defineScene("sky", (scene) => {
  scene.add("camera", { lens: { orthographic: true, height: 360 }, position: [0, 0, 100] });
  scene.add("night", { mesh: square, material: nightPaint, position: [0, 0, -10], scale: [1300, 380, 1] });
  scene.add("basket", { mesh: square, material: basketPaint, position: [0, FLOOR, 0], scale: [64, 64, 1] }).with(Basket);
  scene.add("score", { position: [-290, 130, 2] });
  for (let i = 0; i < 5; i++)
    scene.add(`star${i}`, { mesh: square, material: starPaint, position: [((i * 2) % 5 - 2) * 110, 200 + i * 60, 1], scale: [36, 36, 1] }).with(Star, { fall: 90 + i * 12 });
});

// The game itself: runs in every fixed step. ctx.random gives the same numbers for the same seed, so tests and recordings can repeat it.
defineSystem({
  name: "game.play", reads: [Star], writes: [Transform, Basket],
  run(ctx) {
    const basket = ctx.sceneObject("sky", "basket")!;
    let x = 0, caught = 0;
    ctx.query([Basket, Transform], q => {
      x = Math.max(-HALF_WIDTH, Math.min(HALF_WIDTH, q.Transform.position[0] + (ctx.action("right") - ctx.action("left")) * 360 * ctx.dt));
      q.Transform.position[0] = x;
    });
    ctx.query([Star, Transform], q => {
      for (let i = 0; i < q.count; i++) {
        const at = q.Transform.position.subarray(i * 3, i * 3 + 3);
        at[1] -= q.Star.fall[i] * ctx.dt;
        const hit = Math.abs(at[0] - x) < REACH && Math.abs(at[1] - FLOOR) < REACH;
        if (hit) caught++;
        if (hit || at[1] < -220) {
          at[0] = (ctx.random() * 2 - 1) * HALF_WIDTH;
          at[1] = 220;
        }
      }
    });
    if (caught) ctx.set(basket, Basket, { score: ctx.get(basket, Basket)!.score + caught });
    const score = ctx.get(basket, Basket)!.score + caught;
    ctx.metric("score", score);
    ctx.setLabel(ctx.sceneObject("sky", "score")!, { text: `Stars: ${score}`, size: 28, color: [1, 1, 1, 1] });
  },
});
