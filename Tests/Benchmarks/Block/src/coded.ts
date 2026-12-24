import { defineScene } from "@haniya/engine";
import { addHouses, addStreets, addTrees } from "./block";
import { addView } from "./view";

defineScene("block", scene => {
  addView(scene);
  addHouses(scene.add("houses"));
  addStreets(scene.add("streets"));
  addTrees(scene.add("trees"));
});
