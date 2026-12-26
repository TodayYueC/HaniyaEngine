// The place one is in, what of it is alive, and what can be done there.
import type { EntityId, OpenScene, StepContext, Vec3 } from "@haniya/engine";
import { barrow } from "./barrow";
import { everybody, type Fighter } from "./fighters";
import type { Place } from "./land";
import type { PlaceName } from "./state";
import { summit } from "./summit";
import { vale } from "./vale";

export const places: Record<PlaceName, Place> = { vale, barrow, summit };
/** Something that E does when one stands near it. */
export interface Deed { at: Vec3; reach: number; what: "rest" | "wake" | "enter" | "light" | "take"; open(): boolean; run(ctx: StepContext): void }
export interface World {
  place: Place; scene: OpenScene; /** Counts from when all is there. */ seconds: number; ready: boolean; hero: Fighter; foes: Foe[]; deeds: Deed[];
  /** Everything that moves by a rule of its own, step by step. */ parts: ((ctx: StepContext, dt: number) => void)[]; /** Things that a blow opens or breaks. */ marks: { at: Vec3; reach: number; hit(ctx: StepContext): boolean }[];
  /** Fires that burn already. */ fires: Map<number, () => void>;
}
export interface Foe { f: Fighter; spot: { at: readonly [number, number, number]; turn: number; group: string; wake: number }; awake: boolean; mind: string; wait: number; next: number; blow: number; /** Of the warden. */ phase: number; told: number; pain: number }
export let world: World | undefined;
export const setWorld = (w: World | undefined): void => { world = w; if (!w) everybody.length = 0; };
export const object = (path: string): EntityId => { const e = world!.scene.object(path); if (e === undefined) throw new Error(`${world!.place.name} has no ${path}`); return e; };
