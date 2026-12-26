import { ext } from "@haniya/engine";
let layers = ["default"];
const layerCount = () => layers.length;
function layerIndex(name) {
  const at = layers.indexOf(name);
  if (at < 0) throw new RangeError(`there is no physics layer '${name}'; there are ${layers.join(", ")}`);
  return at;
}
function configure(settings) {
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
  if (steps !== void 0 && !(steps >= 1)) throw new RangeError("steps must be at least 1");
  if (steps !== void 0 || threads !== void 0 || sleep || limits)
    ext.physics_settings(Float64Array.of(steps ?? -1, threads ?? -1, limits?.bodies ?? -1, limits?.pairs ?? -1, limits?.contacts ?? -1, sleep?.speed ?? -1, sleep?.seconds ?? -1));
}
const gravity = () => [...ext.physics_gravity()];
export {
  configure,
  gravity,
  layerCount,
  layerIndex
};
