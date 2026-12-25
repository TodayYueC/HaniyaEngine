import { definePackage, ext } from "@haniya/engine";
import { shaking } from "./camera";
import { forgetPieces } from "./draw";
import { forgetLights } from "./lights";
import { sprites } from "./sprites";
import { tiles } from "./tiles";
import { Camera2D, Cue, Ended, Light2D, Occluder2D, Ordered, Sprite, SpriteAnimation, TileMap } from "./components";
import { lights } from "./lights";
import { sprites as sprites2 } from "./sprites";
import { tiles as tiles2 } from "./tiles";
definePackage("@haniya/2d-kit", {
  state(question) {
    const n = ext.kit2d_measured(), counts = ext.kit2d_atlases(), about = JSON.parse(ext.kit2d_names());
    const entity = question?.entity, map = entity !== void 0 && tiles.ready(entity) ? tiles.about(entity) : void 0, at = question?.tile;
    return {
      milliseconds: n[0],
      lightsMilliseconds: n[1],
      sprites: n[2],
      animations: n[3],
      lightsSeen: n[4],
      shadowLines: n[5],
      atlases: about.map(({ key, names }, i) => ({ key, pictures: names.length, width: counts[3 + i * 6], height: counts[4 + i * 6], pages: counts[5 + i * 6] })),
      maps: Array.from(ext.kit2d_maps()),
      ...question?.names && { names: sprites.names(), clips: Object.keys(sprites.clips()) },
      ...entity !== void 0 && (map ? { map } : { sprite: sprites.now(entity) }),
      ...at && { tile: Object.fromEntries(tiles.about(at.entity).layers.map((l) => [l.name, tiles.get(at.entity, l.name, at.x, at.y)])) }
    };
  },
  // Sprites and clips are all in their components; maps are saved as the pieces that are unlike what was loaded.
  capture(_ctx, keep) {
    const maps = ext.kit2d_save();
    return { maps, entities: Array.from(ext.kit2d_saved(), (e) => keep(e)), shaking: shaking.keep(keep) };
  },
  restore(_ctx, kept, find) {
    ext.kit2d_forget();
    ext.kit2d_restore(kept.maps, BigUint64Array.from(kept.entities, (e) => find(e) ?? 0n));
    shaking.find(kept.shaking, find), forgetPieces(), forgetLights();
  }
});
export {
  Camera2D,
  Cue,
  Ended,
  Light2D,
  Occluder2D,
  Ordered,
  Sprite,
  SpriteAnimation,
  TileMap,
  lights,
  sprites2 as sprites,
  tiles2 as tiles
};
