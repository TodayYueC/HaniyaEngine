// A map of what the build may merge, simplify and cull: many equal rocks with levels of detail, many small different posts, and a model from a file.
import { Mat4, Quat, SeededRng, Vec3, asset, defineAsset, defineMaterial, gen, geometry, type ContentNode, type GeneratorContext, type Lifetime } from "@haniya/engine";

const rock = defineAsset("rock", () => {
  const ball = geometry.sphere({ radius: 0.42, segments: 64, rings: 32 });
  for (let i = 0; i < ball.positions.length; i++) ball.positions[i] *= 1 + 0.12 * Math.sin(ball.positions[i - i % 3] * 9 + ball.positions[i - i % 3 + 1] * 7);
  return gen.mesh(geometry.normals(ball));
});
const posts = Array.from({ length: 40 }, (_, i) => defineAsset(`post${i}`, () => gen.box({ width: 0.12, depth: 0.12, height: 0.4 + (i % 8) * 0.1 })));
export const crate = defineAsset("crate", asset.model("Models/crate.glb"));
// A stud on every corner of the box from the file: once by the build, and once when the game starts, from a model in two files.
const studs = (name: string, file: string, lifetime: Lifetime) => defineAsset(name, (generator: GeneratorContext) => {
  const box = generator.readModel(file, { origin: "bottom" }), corners = new Map<string, Vec3>();
  for (const node of box.nodes) for (const index of node.meshes) {
    const { positions } = box.meshes[index].mesh;
    for (let i = 0; i < positions.length; i += 3) {
      const at = Mat4.transformPoint(node.matrix, [positions[i], positions[i + 1], positions[i + 2]]);
      corners.set(at.map(x => x.toFixed(2)).join(), at);
    }
  }
  return gen.mesh(geometry.merge([...corners.values()].map(position => geometry.transform(geometry.sphere({ radius: 0.05, segments: 8, rings: 6 }), { position }))));
}, { files: [file], lifetime });
export const loaded = studs("loaded", "Models/box.gltf", "load");
const built = studs("built", "Models/crate.glb", "static");
const grey = defineMaterial("grey", { baseColor: [0.4, 0.42, 0.45, 1], roughness: 0.9 });
const wood = defineMaterial("wood", { baseColor: [0.4, 0.24, 0.1, 1], roughness: 0.8 });

export interface Thing { name: string; asset: ContentNode; material?: ContentNode; position: Vec3; rotation: Quat; }
const rng = new SeededRng("yard");
export const things: Thing[] = [
  ...Array.from({ length: 96 }, (_, i) => ({ name: `rock${i}`, asset: rock, material: grey, position: [(i % 12) * 1.2 - 6.6, 0.4, Math.floor(i / 12) * -1.5] as Vec3, rotation: Quat.fromEuler(0, rng.float(0, 6), 0) })),
  ...posts.map((post, i) => ({ name: `post${i}`, asset: post, material: wood, position: [(i % 20) * 0.7 - 6.65, 0.3, i < 20 ? 1.3 : -12.4] as Vec3, rotation: Quat.fromEuler(0, i, 0) })),
  { name: "studs", asset: built, material: wood, position: [-3, 0, 2.6], rotation: Quat.fromEuler(0, 0.5, 0) },
  { name: "crate", asset: crate, position: [0, 0, 2.6], rotation: Quat.fromEuler(0, 0.5, 0) },
];
