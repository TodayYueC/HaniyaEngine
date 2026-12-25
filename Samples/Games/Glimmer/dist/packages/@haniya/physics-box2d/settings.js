import { ext } from "@haniya/engine";
let layers = ["default"];
const layerCount = () => layers.length;
function layerIndex(name) {
  const at = layers.indexOf(name);
  if (at < 0) throw new RangeError(`there is no physics layer '${name}'; there are ${layers.join(", ")}`);
  return at;
}
function configure(settings) {
  const { unitsPerMetre, steps, threads, sleepSpeed } = settings;
  for (const [name, value, least] of [["unitsPerMetre", unitsPerMetre, 1e-6], ["steps", steps, 1], ["threads", threads, 1]])
    if (value !== void 0 && !(value >= least)) throw new RangeError(`${name} must be ${least === 1 ? "at least 1" : "above 0"}`);
  if (unitsPerMetre !== void 0 || steps !== void 0 || threads !== void 0 || sleepSpeed !== void 0)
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
const gravity = () => [...ext.physics2d_gravity()];
export {
  configure,
  gravity,
  layerCount,
  layerIndex
};
