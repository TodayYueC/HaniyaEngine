import { asset, defineScene } from "@haniya/engine";
import { addHouses } from "./block";
import { addView } from "./view";

defineScene("block", scene => {
  addView(scene);
  addHouses(scene.add("houses"));
  for (const name of ["streets", "trees"]) scene.add(name, { model: asset.model(`Models/${name}.glb`) });
});
