const VERSION = 3;
const upgrades = {
  // The flowers were called "game.Plant" and counted their age in steps.
  1(save) {
    save.state.components = save.state.components.map((name) => name === "game.Plant" ? "game.Flower" : name);
    for (const { components } of save.state.entities) {
      const plant = components["game.Plant"];
      if (!plant) continue;
      components["game.Flower"] = { age: Number(plant["steps"]) / 60 };
      delete components["game.Plant"];
    }
  },
  // Flowers got a colour, and the game counts how many were planted.
  2(save) {
    save.planted = 0;
    for (const { components } of save.state.entities) {
      const flower = components["game.Flower"];
      if (flower) flower["hue"] = save.planted++ * 0.17 % 1;
    }
  }
};
function readSave(text) {
  const save = JSON.parse(text);
  if (!(save.version >= 1 && save.version <= VERSION)) throw new Error(`the save is of version ${save.version}, this game knows 1 to ${VERSION}`);
  for (; save.version < VERSION; save.version++) upgrades[save.version](save);
  return save;
}
export {
  VERSION,
  readSave
};
