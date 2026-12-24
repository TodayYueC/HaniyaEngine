// A city block of 96 houses with their windows, streets, trees and cars: E01 shows it made by code, imported from .glb, and mixed.
import { CanvasTexture, Quat, SeededRng, defineAsset, defineMaterial, gen, geometry, type ContentNode, type Mesh, type StaticObject, type Vec3 } from "@haniya/engine";

const box = (width: number, height: number, depth: number, position: Vec3) => geometry.transform(geometry.box({ width, height, depth }), { position });
const shape = (key: string, mesh: () => Mesh) => defineAsset(key, () => gen.mesh(mesh()));
const turned = (yaw: number) => Quat.fromAxisAngle([0, 1, 0], yaw);

const bricks = defineAsset("bricks.picture", () => {
  const c = new CanvasTexture(512, 512), rng = new SeededRng("bricks");
  c.fillStyle = "#b9b2a6";
  c.fillRect(0, 0, 512, 512);
  for (let row = 0; row < 32; row++) for (let i = -1; i < 16; i++) {
    const tone = Math.floor(rng.float(150, 215));
    c.fillStyle = `rgb(${tone},${Math.floor(tone * 0.86)},${Math.floor(tone * 0.76)})`;
    c.fillRect(i * 32 + (row % 2) * 16 + 1, row * 16 + 1, 30, 14);
  }
  return gen.image(c);
});
const paint = {
  walls: ["#d98f6b", "#cdb58a", "#a7b8b0", "#c97f72", "#8fa3b5", "#d8cdb8"].map((color, i) => {
    const part = (at: number) => (parseInt(color.slice(at, at + 2), 16) / 255) ** 2.2;
    return defineMaterial(`wall${i}`, { baseTexture: bricks, baseColor: [part(1), part(3), part(5), 1], roughness: 0.9 });
  }),
  trim: defineMaterial("trim", { baseColor: [0.75, 0.72, 0.66, 1], roughness: 0.7 }),
  roof: defineMaterial("roof", { baseColor: [0.16, 0.1, 0.09, 1], roughness: 0.85 }),
  glass: defineMaterial("glass", { baseColor: [0.05, 0.08, 0.1, 1], roughness: 0.08, metallic: 0.6 }),
  road: defineMaterial("road", { baseColor: [0.07, 0.07, 0.08, 1], roughness: 0.95 }),
  pavement: defineMaterial("pavement", { baseColor: [0.35, 0.34, 0.33, 1], roughness: 0.9 }),
  leaves: defineMaterial("leaves", { baseColor: [0.12, 0.26, 0.07, 1], roughness: 1 }),
  bark: defineMaterial("bark", { baseColor: [0.14, 0.08, 0.05, 1], roughness: 1 }),
  metal: defineMaterial("metal", { baseColor: [0.1, 0.11, 0.12, 1], metallic: 0.9, roughness: 0.4 }),
  cars: [[0.5, 0.03, 0.03], [0.03, 0.1, 0.35], [0.6, 0.6, 0.62], [0.55, 0.35, 0.02]].map(([r, g, b], i) => defineMaterial(`car${i}`, { baseColor: [r, g, b, 1], metallic: 0.3, roughness: 0.25 })),
};

const FLOOR = 3.2, BAY = 2.6;
interface House { bays: number; deep: number; floors: number; walls: ContentNode; trim: ContentNode; roof: ContentNode; }
const houses: House[] = Array.from({ length: 24 }, (_, i) => {
  const bays = 3 + i % 4, deep = 3 + (i * 7) % 3, floors = 3 + (i * 5) % 5, w = bays * BAY, d = deep * BAY, h = floors * FLOOR;
  return {
    bays, deep, floors,
    walls: shape(`house${i}`, () => box(w, h, d, [0, h / 2, 0])),
    trim: shape(`house${i}.trim`, () => geometry.merge([
      box(w + 0.3, 0.5, d + 0.3, [0, 0.25, 0]), box(w + 0.7, 0.35, d + 0.7, [0, h, 0]),
      ...Array.from({ length: floors - 1 }, (_, f) => box(w + 0.16, 0.14, d + 0.16, [0, (f + 1) * FLOOR, 0])),
    ])),
    roof: shape(`house${i}.roof`, () => geometry.merge([
      geometry.transform(geometry.transform(geometry.cylinder({ radiusBottom: Math.SQRT1_2, radiusTop: Math.SQRT1_2 * (0.35 + (i % 3) * 0.2), height: 1, segments: 4 }), { rotation: turned(Math.PI / 4) }), { scale: [w + 0.4, 2.2, d + 0.4], position: [0, h + 1.2, 0] }),
      box(0.8, 2.4, 0.8, [w * 0.25, h + 2, 0]),
    ])),
  };
});
const frame = shape("window.frame", () => geometry.merge([
  box(1.5, 0.12, 0.2, [0, 0.95, 0]), box(1.7, 0.14, 0.32, [0, -0.95, 0.05]), box(0.12, 1.9, 0.18, [-0.7, 0, 0]), box(0.12, 1.9, 0.18, [0.7, 0, 0]),
  box(0.06, 1.8, 0.1, [0, 0, 0]), box(1.3, 0.06, 0.1, [0, 0.3, 0]),
]));
const pane = shape("window.pane", () => box(1.3, 1.8, 0.04, [0, 0, 0]));
const crowns = [1, 2, 3].map(i => shape(`tree${i}`, () => {
  const rng = new SeededRng(`tree${i}`);
  return geometry.merge(Array.from({ length: 5 }, () => geometry.transform(geometry.sphere({ radius: rng.float(0.8, 1.3), segments: 16, rings: 10 }), { position: [rng.float(-0.9, 0.9), rng.float(3.2, 5), rng.float(-0.9, 0.9)] })));
}));
const trunk = shape("trunk", () => geometry.transform(geometry.cylinder({ radiusBottom: 0.2, radiusTop: 0.12, height: 3.4, segments: 10 }), { position: [0, 1.7, 0] }));
const lamp = shape("lamp", () => geometry.merge([geometry.transform(geometry.cylinder({ radiusBottom: 0.09, radiusTop: 0.06, height: 4.4, segments: 10 }), { position: [0, 2.2, 0] }), box(0.9, 0.08, 0.1, [0.4, 4.4, 0]), box(0.5, 0.12, 0.22, [0.75, 4.32, 0])]));
const car = shape("car", () => geometry.merge([box(1.8, 0.6, 4.2, [0, 0.65, 0]), box(1.6, 0.55, 2.2, [0, 1.2, -0.2])]));
const wheels = shape("car.wheels", () => geometry.merge([[-0.85, 1.3], [0.85, 1.3], [-0.85, -1.3], [0.85, -1.3]].map(([x, z]) =>
  geometry.transform(geometry.cylinder({ radiusBottom: 0.36, radiusTop: 0.36, height: 0.24, segments: 20 }), { rotation: Quat.fromAxisAngle([0, 0, 1], Math.PI / 2), position: [x, 0.36, z] }))));
const slab = shape("slab", () => geometry.box({ width: 1, height: 1, depth: 1 }));

const PLOT = 21, STREETS = 6;  // Pairs of rows of eight houses along six streets.
const rowOf = (street: number, side: number) => street * 42 - 105 + side * 13;

export function addHouses(to: StaticObject): void {
  for (let n = 0; n < 96; n++) {
    const street = Math.floor(n / 16), side = n % 2 ? 1 : -1, along = Math.floor(n % 16 / 2);
    const of = houses[(n * 5 + street) % houses.length], front = side < 0 ? 0 : Math.PI, w = of.bays * BAY, d = of.deep * BAY;
    const house = to.add(`house${n}`, { position: [along * PLOT - 73.5, 0, rowOf(street, side) + side * 0.5 * d - side * 5], rotation: turned(front) });
    house.add("walls", { mesh: of.walls, material: paint.walls[n % 6] });
    house.add("trim", { mesh: of.trim, material: paint.trim });
    house.add("roof", { mesh: of.roof, material: paint.roof });
    for (let f = 0; f < of.floors; f++) {
      const y = f * FLOOR + 1.75;
      const put = (name: string, position: Vec3, yaw: number) => {
        house.add(`${name}.frame`, { mesh: frame, material: paint.trim, position, rotation: turned(yaw) });
        house.add(`${name}.pane`, { mesh: pane, material: paint.glass, position, rotation: turned(yaw), castShadows: false });
      };
      for (let b = 0; b < of.bays; b++) {
        put(`f${f}.${b}`, [(b + 0.5) * BAY - w / 2, y, d / 2 + 0.03], 0);
        put(`b${f}.${b}`, [(b + 0.5) * BAY - w / 2, y, -d / 2 - 0.03], Math.PI);
      }
      for (let b = 0; b < of.deep; b++) put(`s${f}.${b}`, [w / 2 + 0.03, y, (b + 0.5) * BAY - d / 2], Math.PI / 2);
    }
  }
}
export function addStreets(to: StaticObject): void {
  to.add("ground", { mesh: slab, material: paint.pavement, position: [0, -0.55, 0], scale: [240, 1, 300] });
  const rng = new SeededRng("cars");
  for (let street = 0; street < STREETS; street++) {
    const z = street * 42 - 105;
    to.add(`road${street}`, { mesh: slab, material: paint.road, position: [0, -0.5, z], scale: [240, 1, 8.5] });
    for (let i = 0; i < 12; i++) {
      to.add(`lamp${street}.${i}`, { mesh: lamp, material: paint.metal, position: [i * 15 - 82, 0, z + (i % 2 ? 5.1 : -5.1)], rotation: turned(i % 2 ? Math.PI / 2 : -Math.PI / 2) });
      const parked = to.add(`car${street}.${i}`, { position: [i * 15 - 88 + rng.float(-3, 3), 0, z + (i % 2 ? 2.9 : -2.9)], rotation: turned(Math.PI / 2 + (i % 2 ? Math.PI : 0)) });
      parked.add("body", { mesh: car, material: rng.pick(paint.cars) });
      parked.add("wheels", { mesh: wheels, material: paint.road });
    }
  }
}
export function addTrees(to: StaticObject): void {
  const rng = new SeededRng("trees");
  for (let i = 0; i < 480; i++) {
    const street = i % STREETS, tree = to.add(`tree${i}`, { position: [rng.float(-100, 100), 0, street * 42 - 84 + rng.float(-3.5, 3.5)], rotation: turned(rng.float(0, 6.28)), scale: rng.float(0.8, 1.5) });
    tree.add("crown", { mesh: rng.pick(crowns), material: paint.leaves });
    tree.add("trunk", { mesh: trunk, material: paint.bark });
  }
}
