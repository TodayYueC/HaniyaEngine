import { bool, defineComponent, defineEvent, entity, f32, i32, str, vec3 } from "@haniya/engine";
const LANTERNS = 7;
const Layer = { World: 1, Interface: 2 };
const Stage = { Title: 0, Sailing: 1, Finale: 2, Evening: 3 };
const Game = defineComponent("bay.Game", {
  stage: i32(),
  delivered: i32(),
  time: f32(),
  best: f32(),
  since: f32(),
  /** 1 on a golden afternoon, 0 at dusk; `day` follows `wantedDay`. */
  day: f32(1),
  wantedDay: f32(1),
  beam: f32(),
  paused: bool(false),
  shake: f32(),
  boat: entity(),
  camera: entity(),
  sun: entity(),
  lamp: entity(),
  beams: entity()
});
const Boat = defineComponent("bay.Boat", { heading: f32(), speed: f32(), turn: f32(), hurt: f32(), effort: f32() });
const Float = { Drifting: 0, Following: 1, Flying: 2, Home: 3 };
const Lantern = defineComponent("bay.Lantern", { index: i32(), state: i32(), order: i32(), time: f32(), from: vec3() });
const Floating = defineComponent("bay.Floating", { height: f32(), yaw: f32() });
const Gull = defineComponent("bay.Gull", { radius: f32(20), height: f32(14), speed: f32(0.3), phase: f32(), side: i32() });
const Dress = defineComponent("bay.Dress", { look: str() });
const Happened = defineEvent("bay.Happened", { what: str(), at: vec3(), count: i32() });
const tell = (ctx, what, at = [0, 0, 0], count = 0) => ctx.emit(Happened, { what, at, count });
function game(ctx) {
  let id;
  ctx.query([Game], (batch) => {
    if (batch.count) id = batch.entities[0];
  });
  const state = id === void 0 ? void 0 : ctx.get(id, Game);
  return id === void 0 || !state ? void 0 : { id, state };
}
function each(ctx, component, fn) {
  const ids = [];
  ctx.query([component], (batch) => {
    for (const id of batch.entities) ids.push(id);
  });
  ids.forEach(fn);
}
export {
  Boat,
  Dress,
  Float,
  Floating,
  Game,
  Gull,
  Happened,
  LANTERNS,
  Lantern,
  Layer,
  Stage,
  each,
  game,
  tell
};
