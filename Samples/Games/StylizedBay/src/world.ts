import { bool, defineComponent, defineEvent, entity, f32, i32, str, vec3, type AnyComponentRef, type EntityId, type StepContext, type Vec3 } from "@haniya/engine";

export const LANTERNS = 7;
/** What a camera sees: the bay, or the drawings of the interface. */
export const Layer = { World: 1, Interface: 2 } as const;

export const Stage = { Title: 0, Sailing: 1, Finale: 2, Evening: 3 } as const;
export const Game = defineComponent("bay.Game", {
  stage: i32(), delivered: i32(), time: f32(), best: f32(), since: f32(),
  /** 1 on a golden afternoon, 0 at dusk; `day` follows `wantedDay`. */
  day: f32(1), wantedDay: f32(1), beam: f32(), paused: bool(false), shake: f32(),
  boat: entity(), camera: entity(), sun: entity(), lamp: entity(), beams: entity(),
});
export const Boat = defineComponent("bay.Boat", { heading: f32(), speed: f32(), turn: f32(), hurt: f32(), effort: f32() });

export const Float = { Drifting: 0, Following: 1, Flying: 2, Home: 3 } as const;
export const Lantern = defineComponent("bay.Lantern", { index: i32(), state: i32(), order: i32(), time: f32(), from: vec3() });

/** Follows the waves, like the boats at the pier. */
export const Floating = defineComponent("bay.Floating", { height: f32(), yaw: f32() });
export const Gull = defineComponent("bay.Gull", { radius: f32(20), height: f32(14), speed: f32(0.3), phase: f32(), side: i32() });
/** Which material of look.ts an entity wears; after a reload it is given the new one. */
export const Dress = defineComponent("bay.Dress", { look: str() });

/** Told to whoever wants to react: sounds, the camera and the interface. */
export const Happened = defineEvent("bay.Happened", { what: str(), at: vec3(), count: i32() });
export type What = "start" | "catch" | "bump" | "lost" | "deliver" | "light" | "finale";
export const tell = (ctx: StepContext, what: What, at: Vec3 = [0, 0, 0], count = 0) => ctx.emit(Happened, { what, at, count });

export function game(ctx: StepContext) {
  let id: EntityId | undefined;
  ctx.query([Game], batch => { if (batch.count) id = batch.entities[0] as EntityId; });
  const state = id === undefined ? undefined : ctx.get(id, Game);
  return id === undefined || !state ? undefined : { id, state };
}

export function each(ctx: StepContext, component: AnyComponentRef, fn: (id: EntityId) => void): void {
  const ids: EntityId[] = [];
  ctx.query([component], batch => { for (const id of batch.entities) ids.push(id as EntityId); });
  ids.forEach(fn);
}
