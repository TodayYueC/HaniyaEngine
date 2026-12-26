import { barrow } from "./barrow";
import { everybody } from "./fighters";
import { summit } from "./summit";
import { vale } from "./vale";
const places = { vale, barrow, summit };
let world;
const setWorld = (w) => {
  world = w;
  if (!w) everybody.length = 0;
};
const object = (path) => {
  const e = world.scene.object(path);
  if (e === void 0) throw new Error(`${world.place.name} has no ${path}`);
  return e;
};
export {
  object,
  places,
  setWorld,
  world
};
