/** Draws maps: an entity below that of the map for each piece of 32 x 32 cells and tile set. */
import { defineSystem, ext, MeshInstance, Transform, type EntityId, type MeshHandle, type StepContext, type Vec4 } from "@haniya/engine";
import { TileMap, TilePiece } from "./components";
import { unlit } from "./lights";
import { materialOf } from "./sprites";

interface Piece { entity: EntityId; mesh: MeshHandle }
interface Shown { edits: number; state: string; pieces: Map<string, Piece> }
const shown = new Map<EntityId, Shown>();
let normals = new Float32Array(0), indices = new Uint32Array(0), lost = true;

// All pieces have the same normals and corners, as many as they need of them.
function shared(quads: number): void {
  if (indices.length >= quads * 6) return;
  normals = new Float32Array(quads * 12).map((_, i) => (i % 3 === 2 ? 1 : 0));
  indices = new Uint32Array(quads * 6).map((_, i) => Math.floor(i / 6) * 4 + [0, 1, 2, 0, 2, 3][i % 6]!);
}
const drop = (ctx: StepContext, p: Piece): void => { if (ctx.alive(p.entity)) ctx.destroy(p.entity); ctx.releaseMesh(p.mesh); };

defineSystem({
  name: "kit2d.tiles", phase: "PostGame", reads: [TileMap], writes: [TilePiece, MeshInstance, Transform], after: ["kit2d.dress"],
  run(ctx) {
    if (lost) {  // Pieces of an earlier world, or of scripts before they were loaded anew.
      lost = false;
      const old: EntityId[] = [];
      ctx.query([TilePiece], (q) => { for (const e of q.entities) old.push(e as EntityId); });
      for (const e of old) ctx.destroy(e);
      ext.kit2d_redraw();
    }
    const maps = new Set(ext.kit2d_maps() as unknown as Iterable<EntityId>);
    for (const [map, s] of shown) if (!maps.has(map)) { for (const p of s.pieces.values()) drop(ctx, p); shown.delete(map); }
    for (const map of maps) {
      let s = shown.get(map);
      if (!s) shown.set(map, (s = { edits: -1, state: "", pieces: new Map() }));
      const look = ctx.get(map, TileMap)!, numbers = ext.kit2d_layers(map).slice(), state = JSON.stringify([look, unlit(look.layers), [...numbers.subarray(1)]]);
      if (numbers[0] === s.edits && state === s.state) continue;
      const paint = (layer: number) => ({ tint: [look.color[0], look.color[1], look.color[2], look.color[3] * numbers[layer * 3 + 2]!] as Vec4, layers: numbers[layer * 3 + 3] ? look.layers : 0, params: [0, 8 * Math.round(Math.min(Math.max(look.glow, 0), 255) * 16) + unlit(look.layers), 0, 0] as Vec4 });
      if (state !== s.state)
        for (const [key, p] of s.pieces) {
          const [layer, , , atlas] = key.split(",").map(Number) as [number, number, number, number];
          if (layer * 3 + 3 >= numbers.length) continue;  // The map has fewer layers now; its pieces go below.
          ctx.set(p.entity, MeshInstance, { material: materialOf(ctx, atlas, look.look), ...paint(layer) }), ctx.setTransform(p.entity, { position: [0, 0, numbers[layer * 3 + 1]!] });
        }
      const dirty = ext.kit2d_dirty(map).slice();
      for (let i = 0; i < dirty.length; i += 3) {
        const [layer, x, y] = [dirty[i]!, dirty[i + 1]!, dirty[i + 2]!], place = `${layer},${x},${y},`, data = ext.kit2d_mesh(map, layer, x, y), ranges = ext.kit2d_ranges(), quads = data.length / 28, left = new Set<string>();
        shared(quads);
        for (let r = 0; r < ranges.length; r += 3) {
          const atlas = ranges[r]!, first = ranges[r + 1]! / 6, count = ranges[r + 2]! / 6, key = place + atlas, known = s.pieces.get(key);
          const mesh = ctx.createMesh({
            positions: data.subarray(first * 12, (first + count) * 12), uvs: data.subarray(quads * 12 + first * 8, quads * 12 + (first + count) * 8), uvs1: data.subarray(quads * 20 + first * 8, quads * 20 + (first + count) * 8),
            normals: normals.subarray(0, count * 12), indices: indices.subarray(0, count * 6),
          });
          left.add(key);
          if (known) { ctx.set(known.entity, MeshInstance, { mesh }), ctx.releaseMesh(known.mesh), (known.mesh = mesh); continue; }
          const entity = ctx.spawn();
          ctx.setParent(entity, map), ctx.setTransform(entity, { position: [0, 0, numbers[layer * 3 + 1]!] });
          ctx.add(entity, TilePiece, { map, layer, x, y, atlas }), ctx.add(entity, MeshInstance, { mesh, material: materialOf(ctx, atlas, look.look), castShadows: false, ...paint(layer) });
          s.pieces.set(key, { entity, mesh });
        }
        for (const [key, p] of s.pieces) if (key.startsWith(place) && !left.has(key)) drop(ctx, p), s.pieces.delete(key);
      }
      s.edits = numbers[0]!, s.state = state;
    }
  },
});
/** @internal */
export const forgetPieces = (): void => { shown.clear(), (lost = true); };
