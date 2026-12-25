/** Pictures, tiles and light for 2D games. README.md beside this package shows how to use it. */
import { definePackage, ext, type EntityId, type SavedPointer } from "@haniya/engine";
import { shaking } from "./camera";
import { forgetPieces } from "./draw";
import { forgetLights } from "./lights";
import { sprites } from "./sprites";
import { tiles } from "./tiles";

export { Camera2D, Cue, Ended, Light2D, Occluder2D, Ordered, Sprite, SpriteAnimation, TileMap } from "./components";
export type { AtlasOptions, ClipOptions, Clips, Pair, PictureOptions } from "./data";
export { lights, type LightSettings } from "./lights";
export { sprites, type LookOptions, type PictureInfo } from "./sprites";
export { tiles, type Cell, type MapInfo, type MapLayer, type MapObject, type MapOptions, type SetOptions, type Sign, type Terrain, type TileAt, type TileInfo, type WayOptions } from "./tiles";

interface Question {
  /** What this one shows, or what its map is like. */ entity?: EntityId;
  /** The tile of every layer at a cell of a map. */ tile?: { entity: EntityId; x: number; y: number };
  /** Names of all pictures and clips. */ names?: boolean;
}
definePackage("@haniya/2d-kit", {
  state(question?: Question) {
    const n = ext.kit2d_measured(), counts = ext.kit2d_atlases(), about = JSON.parse(ext.kit2d_names()) as { key: string; names: string[] }[];
    const entity = question?.entity, map = entity !== undefined && tiles.ready(entity) ? tiles.about(entity) : undefined, at = question?.tile;
    return {
      milliseconds: n[0], lightsMilliseconds: n[1], sprites: n[2], animations: n[3], lightsSeen: n[4], shadowLines: n[5],
      atlases: about.map(({ key, names }, i) => ({ key, pictures: names.length, width: counts[3 + i * 6], height: counts[4 + i * 6], pages: counts[5 + i * 6] })),
      maps: Array.from(ext.kit2d_maps()),
      ...(question?.names && { names: sprites.names(), clips: Object.keys(sprites.clips()) }),
      ...(entity !== undefined && (map ? { map } : { sprite: sprites.now(entity) })),
      ...(at && { tile: Object.fromEntries(tiles.about(at.entity).layers.map((l) => [l.name, tiles.get(at.entity, l.name, at.x, at.y)])) }),
    };
  },
  // Sprites and clips are all in their components; maps are saved as the pieces that are unlike what was loaded.
  capture(_ctx, keep) {
    const maps = ext.kit2d_save();
    return { maps, entities: Array.from(ext.kit2d_saved(), (e) => keep(e as EntityId)), shaking: shaking.keep(keep) };
  },
  restore(_ctx, kept: { maps: string; entities: readonly SavedPointer[]; shaking: [never, [number, number]][] }, find) {
    ext.kit2d_forget();
    ext.kit2d_restore(kept.maps, BigUint64Array.from(kept.entities, (e) => find(e) ?? 0n));
    shaking.find(kept.shaking, find as never), forgetPieces(), forgetLights();
  },
});
