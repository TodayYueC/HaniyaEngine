import { ext, type ReadonlyVec3 } from "@haniya/engine";

let layers: string[] = ["default"];
export const layerCount = () => layers.length;
export function layerIndex(name: string): number {
  const at = layers.indexOf(name);
  if (at < 0) throw new RangeError(`there is no physics layer '${name}'; there are ${layers.join(", ")}`);
  return at;
}

export interface Settings {
  /** Metres in a second, every second; [0, -9.81, 0] when never set. May change while the game runs. */
  gravity?: ReadonlyVec3;
  /** Names for Collider.layer and Character.layer, beside "default". All of them meet, */
  layers?: readonly string[];
  /** but for these pairs: [["debris", "debris"], ["ghost", "default"]]. */
  apart?: readonly (readonly [string, string])[];
  /** Steps of the simulation in a step of the game: 2 or more for high towers, fast wheels and stiff ropes. */
  steps?: number;
  /** Threads that it may use; 0 takes half of the processor. The result is the same with any number. */
  threads?: number;
  /** A body falls asleep when no point of it was faster than `speed` for so many seconds. */
  sleep?: { speed?: number; seconds?: number };
  /** Room that is set aside; an error says which one to raise. */
  limits?: { bodies?: number; pairs?: number; contacts?: number };
}

/** Settings of the whole world, best called once at the top of a module. What is left out stays as it is. */
export function configure(settings: Settings): void {
  if (settings.gravity) ext.physics_gravity(Float32Array.from(settings.gravity));
  if (settings.layers || settings.apart) {
    const next = settings.layers ? ["default", ...settings.layers.filter((name) => name !== "default")] : layers;
    if (new Set(next).size !== next.length || next.some((name) => !name || name.includes("\n"))) throw new RangeError("physics layers need names that differ");
    const before = layers;
    layers = next;
    try {
      ext.physics_layers(next.join("\n"), Uint32Array.from((settings.apart ?? []).flat(), layerIndex));
    } catch (error) {
      layers = before;
      throw error;
    }
  }
  const { steps, threads, sleep, limits } = settings;
  if (steps !== undefined && !(steps >= 1)) throw new RangeError("steps must be at least 1");
  if (steps !== undefined || threads !== undefined || sleep || limits)
    ext.physics_settings(Float64Array.of(steps ?? -1, threads ?? -1, limits?.bodies ?? -1, limits?.pairs ?? -1, limits?.contacts ?? -1, sleep?.speed ?? -1, sleep?.seconds ?? -1));
}
export const gravity = (): [number, number, number] => [...ext.physics_gravity()] as [number, number, number];
