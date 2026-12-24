import { Quat, Transform, defineAsset, defineComponent, defineMaterial, defineScene, defineSystem, f32, gen, geometry } from "@haniya/engine";

// Models. haniya build makes them once; the game that players get only loads them.
const tower = defineAsset("tower", () => gen.mesh(geometry.merge([
  geometry.box({ width: 2, height: 4, depth: 2 }),
  geometry.transform(geometry.cylinder({ radiusBottom: 1.6, radiusTop: 0, height: 1.8 }), { position: [0, 2.9, 0] }),
])));
const ground = defineAsset("ground", () => gen.box({ width: 40, height: 0.2, depth: 40 }));
const ball = defineAsset("ball", () => gen.sphere({ radius: 0.6 }));

const Player = defineComponent("game.Player", { speed: f32(6) });

// Materials and the map are made once too. Every object can be moved, dressed or deleted by hand, and stays so
// when this code runs again.
const stone = defineMaterial("stone", { baseColor: [0.55, 0.6, 0.7, 1], roughness: 0.8 });
const grass = defineMaterial("grass", { baseColor: [0.3, 0.5, 0.25, 1], roughness: 1 });
const gold = defineMaterial("gold", { baseColor: [1, 0.7, 0.2, 1], metallic: 1, roughness: 0.3 });

defineScene("yard", (scene) => {
  scene.add("ground", { mesh: ground, material: grass });
  const towers = scene.add("towers", { position: [0, 2, -8] });
  for (let i = 0; i < 5; i++) towers.add(`tower${i}`, { mesh: tower, material: stone, position: [(i - 2) * 5, 0, 0] });
  scene.add("player", { mesh: ball, material: gold, position: [0, 0.7, 0] }).with(Player);
  scene.add("camera", { lens: {}, position: [0, 7, 14], rotation: Quat.fromAxisAngle([1, 0, 0], -0.4) });
  scene.add("sun", { light: { kind: "directional", intensity: 1, castShadows: true }, rotation: Quat.fromAxisAngle([1, 0.4, 0], -0.9) });
});

defineSystem({
  name: "game.start", phase: "Begin",
  run(ctx) { if (ctx.tick === 0n) ctx.setAtmosphere({}); },
});

// The game itself: runs in every fixed step.
defineSystem({
  name: "game.move", reads: [Player], writes: [Transform], after: ["game.start"],
  run(ctx) {
    const turn = ctx.action("right") - ctx.action("left");
    ctx.query([Player, Transform], q => {
      for (let i = 0; i < q.count; i++) q.Transform.position[i * 3] += turn * q.Player.speed[i] * ctx.dt;
    });
  },
});
