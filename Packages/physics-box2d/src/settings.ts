import { ext, type ReadonlyVec2 } from "@haniya/engine";

let layers: string[] = ["default"];
export const layerCount = () => layers.length;
export function layerIndex(name: string): number {
  const at = layers.indexOf(name);
  if (at < 0) throw new RangeError(`there is no physics layer '${name}'; there are ${layers.join(", ")}`);
  return at;
}

export interface Settings {
  /** How many units of the game are a metre: 1 when a person is 2 units tall, 32 when they are 64. Bodies of 0.1 to 10 metres behave best. */
  unitsPerMetre?: number;
  /** Units in a second, every second; 9.81 metres downwards when never set. May change while the game runs. */
  gravity?: ReadonlyVec2;
  /** Names for Collider.layer, beside "default", up to 64 in all. All of them meet, */
  layers?: readonly string[];
  /** but for these pairs: [["debris", "debris"], ["ghost", "default"]]. */
  apart?: readonly (readonly [string, string])[];
  /** Steps of the simulation in a step of the game, 4 by default. */
  steps?: number;
  /** Threads that it may use, 1 by default; more pay off from some thousand bodies on. The result is the same with any number. */
  threads?: number;
  /** A body falls asleep when it was slower than this for half a second. */
  sleepSpeed?: number;
}

/** Settings of the whole world, best called once at the top of a module. What is left out stays as it is. */
export function configure(settings: Settings): void {
  const { unitsPerMetre, steps, threads, sleepSpeed } = settings;
  for (const [name, value, least] of [["unitsPerMetre", unitsPerMetre, 1e-6], ["steps", steps, 1], ["threads", threads, 1]] as const)
    if (value !== undefined && !(value >= least)) throw new RangeError(`${name} must be ${least === 1 ? "at least 1" : "above 0"}`);
  if (unitsPerMetre !== undefined || steps !== undefined || threads !== undefined || sleepSpeed !== undefined)
    ext.physics2d_settings(Float64Array.of(unitsPerMetre ?? -1, steps ?? -1, threads ?? -1, sleepSpeed ?? -1));
  if (settings.gravity) ext.physics2d_gravity(Float32Array.from(settings.gravity));
  if (settings.layers || settings.apart) {
    const next = settings.layers ? ["default", ...settings.layers.filter((name) => name !== "default")] : layers;
    if (new Set(next).size !== next.length || next.some((name) => !name || name.includes("\n"))) throw new RangeError("physics layers need names that differ");
    const before = layers;
    layers = next;
    try {
      ext.physics2d_layers(next.join("\n"), Uint32Array.from((settings.apart ?? []).flat(), layerIndex));
    } catch (error) {
      layers = before;
      throw error;
    }
  }
}
export const gravity = (): [number, number] => [...ext.physics2d_gravity()] as [number, number];
