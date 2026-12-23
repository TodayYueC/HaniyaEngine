import { Mat4, Quat, SeededRng, Vec3, geometry, type Mesh } from "@haniya/engine";
import { Builder, paint } from "./color";

/** Two meshes that belong together: painted matter, and what glows at night. */
export interface Parts { solid: Mesh; glass: Mesh; }

const turnZ = (angle: number) => Quat.fromAxisAngle([0, 0, 1], angle);
const turnX = (angle: number) => Quat.fromAxisAngle([1, 0, 0], angle);
const turnY = (angle: number) => Quat.fromAxisAngle([0, 1, 0], angle);

/** A timber-framed house whose door faces +z, standing on y = 0 with a foundation that reaches down a slope. */
export function house(seed: number, wall: string, roof: string, shop = false): Parts {
  const rng = new SeededRng(seed), solid = new Builder(), glass = new Builder();
  const w = rng.float(4.2, 5.6), d = rng.float(4, 5), floors = shop ? 2 : rng.int(1, 2), storey = 2.5, h = floors * storey;
  solid.box([w + 0.3, 5, d + 0.3], paint.stone, [0, -2.2, 0]);
  solid.box([w, h, d], wall, [0, h / 2 + 0.3, 0]);
  const top = h + 0.3, beam = 0.16;
  for (const x of [-1, 1]) for (const z of [-1, 1]) solid.box([beam, h, beam], paint.timber, [x * (w / 2), top - h / 2, z * (d / 2)]);
  for (let f = 0; f <= floors; f++) for (const z of [-1, 1]) solid.box([w + 0.1, beam, 0.12], paint.timber, [0, 0.36 + f * storey - (f === floors ? 0.08 : 0), z * (d / 2 + 0.01)]);

  // Two thick slabs and the triangles below them.
  const rise = rng.float(1.7, 2.4), over = 0.5, half = w / 2 + over, tilt = Math.atan2(rise, w / 2), run = Math.hypot(half, half * Math.tan(tilt));
  const gable = geometry.extrude({ rings: [[-w / 2, 0, w / 2, 0, 0, rise]], depth: d });
  solid.add(gable, wall, { position: [0, top, -d / 2] });
  for (const side of [-1, 1]) {
    solid.add(geometry.box({ width: run, height: 0.2, depth: d + 1 }), roof, {
      position: [side * half / 2, top + rise - (half / 2) * Math.tan(tilt) + 0.12, 0], rotation: turnZ(-side * tilt),
    });
    for (const z of [-1, 1]) solid.add(geometry.box({ width: run, height: 0.14, depth: 0.1 }), paint.dark, {
      position: [side * half / 2, top + rise - (half / 2) * Math.tan(tilt) + 0.02, z * (d / 2 + 0.47)], rotation: turnZ(-side * tilt),
    });
  }
  solid.box([0.24, 0.24, d + 1.06], paint.dark, [0, top + rise + 0.17, 0]);
  const chimney: Vec3 = [w * rng.pick([-0.27, 0.27]), top + rise * 0.85, -d * 0.2];
  solid.box([0.55, 1.9, 0.55], paint.stone, chimney).box([0.72, 0.16, 0.72], paint.dark, [chimney[0], chimney[1] + 0.98, chimney[2]]);

  const window = (x: number, y: number, z: number, angle: number, size = 0.85) => {
    const place = (offset: Vec3): Vec3 => Vec3.add([x, y, z], Quat.rotate(turnY(angle), offset)), r = turnY(angle);
    glass.box([size, size * 1.15, 0.05], paint.lamp, place([0, 0, 0.03]), r);
    for (const side of [-1, 1]) {
      solid.box([0.1, size * 1.15 + 0.2, 0.12], paint.white, place([side * (size / 2 + 0.03), 0, 0.05]), r);
      solid.box([size * 0.42, size * 1.15 + 0.1, 0.07], rng.bool(0.5) ? paint.teal : paint.coral, place([side * (size * 0.72 + 0.08), 0, 0.06]), r);
      solid.box([size + 0.16, 0.1, 0.12], paint.white, place([0, side * (size * 0.575 + 0.05), 0.05]), r);
    }
    solid.box([0.06, size * 1.15, 0.1], paint.white, place([0, 0, 0.05]), r).box([size, 0.06, 0.1], paint.white, place([0, 0.05, 0.05]), r);
    solid.box([size + 0.35, 0.12, 0.3], paint.timber, place([0, -size * 0.575 - 0.14, 0.14]), r);
    if (rng.bool(0.6)) for (let i = 0; i < 4; i++) solid.add(geometry.sphere({ radius: 0.13, segments: 6, rings: 4 }), rng.pick([paint.blossom, paint.moss, paint.leaf]), { position: place([(i - 1.5) * size * 0.3, -size * 0.575 + 0.02, 0.2]) });
  };
  const door = shop ? 0.9 : rng.float(-w * 0.2, w * 0.2);
  solid.box([1.15, 2.05, 0.1], paint.dark, [door, 1.35, d / 2 + 0.03]).box([0.95, 1.9, 0.1], shop ? paint.teal : rng.pick([paint.coral, paint.slate, paint.plum]), [door, 1.28, d / 2 + 0.07]);
  solid.box([1.7, 0.24, 0.8], paint.stone, [door, 0.2, d / 2 + 0.45]);
  if (shop) {
    glass.box([1.9, 1.25, 0.05], paint.lamp, [-1.1, 1.55, d / 2 + 0.03]);
    solid.box([2.1, 0.14, 0.35], paint.timber, [-1.1, 0.86, d / 2 + 0.12]);
    for (let i = 0; i < 9; i++) solid.box([0.27, 0.06, 1.15], i % 2 ? paint.white : roof, [-2.18 + i * 0.27, 2.45, d / 2 + 0.55], turnX(0.42));
  } else window(door > 0 ? door - w * 0.42 : door + w * 0.42, 1.6, d / 2, 0);
  for (let f = 1; f < floors; f++) for (const x of [-1, 1]) window(x * w * 0.25, f * storey + 1.65, d / 2, 0);
  for (let f = 0; f < floors; f++) { window(w / 2, f * storey + 1.6, 0, Math.PI / 2); window(-w / 2, f * storey + 1.6, 0, -Math.PI / 2); }
  if (rise > 1.9) window(0, top + rise * 0.36, d / 2, 0, 0.6);
  return { solid: solid.build(), glass: glass.build() };
}

export const LAMP_HEIGHT = 15.1;

/** Bands of white and red, a gallery and the room with the lamp. */
export function lighthouse(): Parts & { lamp: Mesh } {
  const solid = new Builder(), glass = new Builder(), lamp = new Builder(), bands = 6, tall = 13, radius = (t: number) => 2.35 - 0.95 * t;
  solid.rod(4.2, 3, paint.stone, [0, -0.9, 0], 3.7, 12).rod(3.5, 0.4, paint.rock, [0, 0.75, 0], 3.5, 12);
  for (let i = 0; i < bands; i++)
    solid.rod(radius(i / bands), tall / bands, i % 2 ? paint.coral : paint.white, [0, 0.9 + ((i + 0.5) * tall) / bands, 0], radius((i + 1) / bands), 20);
  for (let i = 0; i < 3; i++) {
    const turn = 0.5 - i * 1.1, y = 4.6 + i * 3.4, r = radius((y - 0.9) / tall), out = Quat.rotate(turnY(turn), [0, 0, r]);
    glass.box([0.6, 1, 0.14], paint.lamp, [out[0], y, out[2]], turnY(turn));
    solid.box([0.84, 1.24, 0.12], paint.dark, [out[0] * 0.985, y, out[2] * 0.985], turnY(turn));
  }
  solid.box([1.25, 2.2, 0.5], paint.dark, [-1.62, 2, 1.62], turnY(-Math.PI / 4)).box([1, 2, 0.56], paint.teal, [-1.62, 1.9, 1.62], turnY(-Math.PI / 4));
  solid.rod(1.35, 0.5, paint.stone, [0, 13.95, 0], 2.15, 20).rod(2.2, 0.16, paint.dark, [0, 14.25, 0], 2.2, 20);
  for (let i = 0; i < 14; i++) solid.rod(0.035, 0.9, paint.dark, [2.05 * Math.cos((i * Math.PI) / 7), 14.75, 2.05 * Math.sin((i * Math.PI) / 7)], 0.035, 5);
  for (const y of [14.8, 15.2]) solid.add(geometry.torus({ radius: 2.05, tube: 0.045, segments: 28, tubeSegments: 6 }), paint.dark, { position: [0, y, 0] });
  lamp.rod(0.95, 1.7, paint.lamp, [0, LAMP_HEIGHT, 0], 0.95, 12);
  for (let i = 0; i < 6; i++) solid.rod(0.06, 1.8, paint.dark, [1.02 * Math.cos((i * Math.PI) / 3), LAMP_HEIGHT, 1.02 * Math.sin((i * Math.PI) / 3)], 0.06, 6);
  solid.rod(1.55, 1.25, paint.coral, [0, 16.6, 0], 0.12, 16).add(geometry.sphere({ radius: 0.24, segments: 10, rings: 8 }), paint.straw, { position: [0, 17.35, 0] });
  return { solid: solid.build(), glass: glass.build(), lamp: lamp.build() };
}

/** Planks on posts from z = 0 to z = length; the deck is at y = 0. */
export function pier(length: number, width: number, seed: number): Mesh {
  const rng = new SeededRng(seed), out = new Builder(), planks = Math.round(length / 0.42);
  for (let i = 0; i < planks; i++)
    out.box([width + rng.float(-0.14, 0.14), 0.12, 0.37], rng.bool(0.75) ? paint.plank : paint.timber, [rng.float(-0.05, 0.05), rng.float(-0.015, 0.015), (i + 0.5) * 0.42], turnY(rng.float(-0.025, 0.025)));
  for (const x of [-1, 1]) {
    out.box([0.18, 0.2, length], paint.dark, [x * width * 0.36, -0.17, length / 2]);
    for (let z = 0.5; z < length + 0.3; z += 2.6) out.rod(0.15, 5.4, paint.timber, [x * (width / 2 + 0.05), -2 + rng.float(-0.1, 0.15), Math.min(z, length - 0.2)], 0.13, 8);
  }
  return out.build();
}

/** A post with an arm for a hanging lamp. */
export function lampPost(): Parts {
  const solid = new Builder().rod(0.09, 3, paint.dark, [0, 1.5, 0], 0.07, 8).box([0.75, 0.09, 0.09], paint.dark, [0.3, 2.9, 0]);
  solid.add(geometry.cylinder({ radiusBottom: 0.22, radiusTop: 0.05, height: 0.16, segments: 8 }), paint.dark, { position: [0.6, 2.66, 0] });
  return { solid: solid.build(), glass: new Builder().rod(0.12, 0.3, paint.lamp, [0.6, 2.42, 0], 0.16, 8).build() };
}

/** Little flags on a line between two points; v is 1 at their tips, for the wind. */
export function bunting(from: Vec3, to: Vec3, sag: number, flags: number): Mesh {
  const tones = [paint.coral, paint.straw, paint.teal, paint.white, paint.blossom], out = new Builder();
  const at = (t: number): Vec3 => { const p = Vec3.lerp(from, to, t); return [p[0], p[1] - Math.sin(t * Math.PI) * sag, p[2]]; };
  for (let i = 0; i < flags; i++) {
    const a = at((i + 0.15) / flags), b = at((i + 0.85) / flags), tip = Vec3.lerp(a, b, 0.5);
    tip[1] -= 0.5;
    out.add({ positions: new Float32Array([...a, ...b, ...tip]), indices: new Uint32Array([0, 2, 1]), normals: new Float32Array([0, 0.3, 0.95, 0, 0.3, 0.95, 0, 0.3, 0.95]), uvs: new Float32Array([0, 0, 1, 0, 0.5, 1]) }, tones[i % tones.length]);
  }
  for (let i = 0; i < 16; i++) {
    const a = at(i / 16), b = at((i + 1) / 16), along = Vec3.sub(b, a);
    const line = geometry.box({ width: 0.03, height: 0.03, depth: Vec3.length(along) + 0.02 });
    line.uvs = undefined;
    out.add(line, paint.dark, { position: Vec3.lerp(a, b, 0.5), rotation: Quat.look(along) });
  }
  return out.build();
}

/** A stone with flat faces that suggest strokes of a brush. */
export function rock(seed: number): Mesh {
  const rng = new SeededRng(seed), mesh = geometry.sphere({ radius: 1, segments: 9, rings: 6 }), p = mesh.positions;
  const cuts = Array.from({ length: 9 }, () => ({ n: rng.onSphere(), d: rng.float(0.62, 0.92) }));
  for (let i = 0; i < p.length; i += 3) {
    let v: Vec3 = [p[i], p[i + 1], p[i + 2]];
    for (const { n, d } of cuts) { const beyond = Vec3.dot(v, n) - d; if (beyond > 0) v = Vec3.addScaled(v, n, -beyond); }
    p.set(v, i);
  }
  const flat = new Float32Array(mesh.indices.length * 3);
  mesh.indices.forEach((v, i) => flat.set(p.subarray(v * 3, v * 3 + 3), i * 3));
  return new Builder().add(geometry.normals({ positions: flat, indices: Uint32Array.from({ length: mesh.indices.length }, (_, i) => i) }) , paint.rock).build();
}

/** v grows with the height, so that tops move most. */
function rooted(mesh: Mesh, tall: number): Mesh {
  const uvs = new Float32Array((mesh.positions.length / 3) * 2);
  for (let i = 0; i < uvs.length / 2; i++) uvs[i * 2 + 1] = Math.max(0, mesh.positions[i * 3 + 1] / tall);
  return { ...mesh, uvs };
}

export function pine(seed: number): Mesh {
  const rng = new SeededRng(seed), out = new Builder().rod(0.2, 1.6, paint.dark, [0, 0.5, 0], 0.14, 7), tiers = rng.int(3, 4);
  for (let i = 0; i < tiers; i++) {
    const t = i / tiers, r = 1.55 * (1 - t * 0.68);
    out.add(geometry.cylinder({ radiusBottom: r, radiusTop: r * 0.08, height: 1.75, segments: 9 }), i % 2 ? "#3a7d62" : paint.pine, { position: [rng.float(-0.06, 0.06), 1.75 + i * 0.98, rng.float(-0.06, 0.06)], rotation: turnY(rng.float(0, 1)) });
  }
  return rooted(out.build(), 5);
}

export function tree(seed: number, tones: readonly string[]): Mesh {
  const rng = new SeededRng(seed), out = new Builder().rod(0.24, 2.4, paint.timber, [0, 0.9, 0], 0.15, 7);
  for (let i = 0; i < 6; i++) {
    const a = (i * Math.PI * 2) / 5, r = i === 5 ? 0 : 0.8;
    out.add(geometry.sphere({ radius: rng.float(0.8, 1.15), segments: 9, rings: 6 }), rng.pick(tones), { position: [Math.cos(a) * r, 2.6 + (i === 5 ? 0.75 : rng.float(-0.2, 0.3)), Math.sin(a) * r], scale: [1, 0.82, 1] });
  }
  return rooted(out.build(), 4);
}

/** A tuft of blades, sometimes with flowers, 1.7 m across. */
export function grass(seed: number, blades: number, flower?: string): Mesh {
  const rng = new SeededRng(seed), out = new Builder();
  for (let i = 0; i < blades; i++) {
    const [x, z] = rng.inCircle(0.85), tall = rng.float(0.28, 0.62), wide = rng.float(0.035, 0.06), a = rng.float(0, Math.PI), lean = rng.inCircle(0.16);
    const dx = Math.cos(a) * wide, dz = Math.sin(a) * wide, tip: Vec3 = [x + lean[0], tall, z + lean[1]];
    // Lit like the ground they grow from, not each on its own.
    const up = new Float32Array([0, 1, 0, 0, 1, 0, 0, 1, 0]);
    out.add({ positions: new Float32Array([x - dx, 0, z - dz, x + dx, 0, z + dz, ...tip]), indices: new Uint32Array([0, 1, 2]), normals: up, uvs: new Float32Array([0, 0, 1, 0, 0.5, 1]) }, rng.pick(["#7fb04f", "#93c25c", "#689c48"]));
    if (flower && i % 9 === 0) out.add(rooted(geometry.transform(geometry.sphere({ radius: 0.06, segments: 5, rings: 3 }), { position: tip }), 0.6), flower);
  }
  return out.build();
}

/** Body and one wing of a gull; the other wing is the same one turned around. */
export function gull(): { body: Mesh; wing: Mesh } {
  const body = new Builder().add(geometry.sphere({ radius: 0.16, segments: 10, rings: 6 }), paint.white, { scale: [1, 0.8, 2.4] })
    .add(geometry.sphere({ radius: 0.11, segments: 8, rings: 5 }), paint.white, { position: [0, 0.07, -0.38] })
    .add(geometry.cylinder({ radiusBottom: 0.04, radiusTop: 0, height: 0.16, segments: 6 }), paint.straw, { position: [0, 0.05, -0.54], rotation: turnX(-Math.PI / 2) }).build();
  const corners = [[0, 0, -0.16], [0.55, 0.05, -0.24], [1.15, 0, 0.02], [0.5, 0.03, 0.12], [0, 0, 0.18]];
  const wing = new Builder().add(geometry.normals({ positions: new Float32Array(corners.flat()), indices: new Uint32Array([0, 4, 3, 0, 3, 1, 1, 3, 2]) }), "#dfe3e6").build();
  return { body, wing };
}

/** A cone of light along -z that fades to its end through v. */
export function beam(length: number): Mesh {
  const mesh = geometry.transform(geometry.cylinder({ radiusBottom: 3.4, radiusTop: 0.5, height: length, segments: 24, caps: false }), Mat4.compose([0, 0, -length / 2], turnX(Math.PI / 2)));
  const uvs = new Float32Array((mesh.positions.length / 3) * 2);
  for (let i = 0; i < uvs.length / 2; i++) uvs[i * 2 + 1] = Math.min(1, -mesh.positions[i * 3 + 2] / length);
  return { ...mesh, uvs };
}
