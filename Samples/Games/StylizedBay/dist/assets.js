import { asset, defineAsset, gen } from "@haniya/engine";
import { banner, fishSign, teaSign, towerSign } from "./signs";
import { groundTexture } from "./terrain";
const picture = (key, canvas) => defineAsset(key, () => gen.image(canvas(), { key: `${key}.pixels` }));
const picturesOf = {
  fish: picture("sign.fish", fishSign),
  tea: picture("sign.tea", teaSign),
  pier: picture("sign.pier.image", towerSign),
  festival: picture("banner.image", banner)
};
const props = { boat: asset.model("Props/boat.glb"), lantern: asset.model("Props/lantern.glb"), barrel: asset.model("Props/barrel.glb"), crate: asset.model("Props/crate.glb") };
const depths = defineAsset("ground.heights", () => gen.image({ ...groundTexture(), format: "r16f", usage: "data" }));
export {
  depths,
  picturesOf,
  props
};
