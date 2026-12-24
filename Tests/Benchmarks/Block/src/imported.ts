import { asset, defineScene } from "@haniya/engine";
import { addView } from "./view";

defineScene("block", scene => {
  addView(scene);
  for (const name of ["houses", "streets", "trees"]) scene.add(name, { model: asset.model(`Models/${name}.glb`) });
});
