import { asset, defineAsset, gen } from "@haniya/engine";
import { banner, fishSign, teaSign, towerSign } from "./signs";
import { groundTexture } from "./terrain";

const picture = (key: string, canvas: () => { width: number; height: number; pixels: Uint8Array }) => defineAsset(key, () => gen.image(canvas(), { key: `${key}.pixels` }));
export const picturesOf = {
  fish: picture("sign.fish", fishSign), tea: picture("sign.tea", teaSign), pier: picture("sign.pier.image", towerSign), festival: picture("banner.image", banner),
};
export const props = { boat: asset.model("Props/boat.glb"), lantern: asset.model("Props/lantern.glb"), barrel: asset.model("Props/barrel.glb"), crate: asset.model("Props/crate.glb") };
/** Heights of the ground, for the water. */
export const depths = defineAsset("ground.heights", () => gen.image({ ...groundTexture(), format: "r16f", usage: "data" }));
