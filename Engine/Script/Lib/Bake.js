// bake.* and defineSky: images that shaders draw while the game is built, declared like any other content.
(native, lib) => {
  "use strict";
  const isNode = (v) => typeof v === "object" && v !== null && typeof v.__nodeKey === "string";
  const fail = (what) => { throw new TypeError(what); };
  const checked = (what, desc, known) => {
    if (typeof desc !== "object" || desc === null) fail(`${what}: expected a description`);
    for (const name of Object.keys(desc)) if (!known.includes(name)) fail(`${what} has no ${name}; it takes ${known.join(", ")}`);
    return desc;
  };
  const image = (what, value) => (isNode(value) ? value.__nodeKey : fail(`${what} takes an image as content, as asset.texture, gen.image or bake.texture return it`));
  const images = (what, textures = {}) => Object.entries(textures).map(([name, value]) => [name, image(`${what}: textures.${name}`, value)]);
  const packed = (node, compress = "none") => (compress === "none" ? node : native.compress(node, { compress }));

  const texture = (desc) => {
    checked("bake.texture", desc, ["shader", "width", "height", "uniforms", "textures", "usage", "format", "filter", "wrap", "mipmaps", "compress"]);
    const { compress, ...rest } = desc;
    return packed(native.bake("texture", rest, images("bake.texture", desc.textures)), compress);
  };

  const from = { baseTexture: "haniyaBaseColor", normalTexture: "haniyaNormal", metallicRoughnessTexture: "haniyaMetallicRoughness", occlusionTexture: "haniyaOcclusion", emissiveTexture: "haniyaEmissive" };
  const maps = {
    baseColor: { map: "baseColor", slots: ["baseTexture"], factors: { baseColor: [1, 1, 1, 1] } },
    normal: { map: "normal", slots: ["normalTexture"], factors: { normalScale: 1 } },
    orm: { map: "occlusionRoughnessMetallic", slots: ["occlusionTexture", "metallicRoughnessTexture"], factors: { roughness: 1, metallic: 1, occlusionStrength: 1 } },
    emissive: { map: "emissive", slots: ["emissiveTexture"], factors: { emissive: [1, 1, 1] } },
    clearcoat: { map: "clearcoat", slots: ["clearcoatTexture", "clearcoatRoughnessTexture"], factors: { clearcoat: 1, clearcoatRoughness: 1 } },
    clearcoatNormal: { map: "clearcoatNormal", slots: ["clearcoatNormalTexture"], factors: { clearcoatNormalScale: 1 } },
    sheen: { map: "sheen", slots: ["sheenColorTexture", "sheenRoughnessTexture"], factors: { sheenColor: [1, 1, 1], sheenRoughness: 1 } },
    anisotropy: { map: "anisotropy", slots: ["anisotropyTexture"], factors: { anisotropy: 1, anisotropyRotation: 0 } },
    iridescence: { map: "iridescence", slots: ["iridescenceTexture", "iridescenceThicknessTexture"], factors: { iridescence: 1 } },
  };
  const fields = { clearcoat: 1, clearcoatNormal: 1, sheen: 2, anisotropy: 4, iridescence: 8 };
  const material = (desc) => {
    if (typeof desc !== "object" || desc === null) fail("bake.material: expected a description");
    const { shader, width, height, uniforms, textures, mesh, uv, slot, allowSharedUv, maps: wanted = ["baseColor", "normal", "orm", "emissive"], filter, wrap, mipmaps, compress, ...rest } = desc;
    const given = images("bake.material", textures);
    for (const [field, name] of Object.entries(from)) {
      if (rest[field] === undefined || rest[field] === null) continue;
      given.push([name, image(`bake.material: ${field}`, rest[field])]);
      delete rest[field];
    }
    if (mesh !== undefined && !isNode(mesh)) fail("bake.material: mesh takes a model as content, as gen.* and asset.model return it");
    // What the surface is before the hook. Images of the other slots stay with the material, and the hook does not see them.
    const start = Object.fromEntries(Object.entries(rest).filter(([name]) => !name.endsWith("Texture")));
    const extra = wanted.reduce((all, name) => all | (fields[name] ?? 0), 0);
    if (wanted.includes("clearcoat")) delete rest.clearcoat, delete rest.clearcoatRoughness;
    for (const name of wanted) {
      const one = maps[name] ?? fail(`bake.material: maps has no ${name}; there are ${Object.keys(maps).join(", ")}`);
      const taken = one.slots.find((field) => rest[field] !== undefined && rest[field] !== null);
      if (taken) fail(`bake.material: ${taken} would be replaced by the baked map ${name}; give that image to the shader in textures, or leave ${name} out of maps`);
      const node = packed(native.bake("surface", { shader, width, height, uniforms, filter, wrap, mipmaps, map: one.map, material: start, fields: extra, uv, slot, allowSharedUv }, given, mesh?.__nodeKey), compress);
      for (const field of one.slots) rest[field] = uv ? { texture: node, uv } : node;
      Object.assign(rest, one.factors);
    }
    return rest;
  };

  const grade = (desc) => {
    checked("bake.grade", desc, ["shader", "uniforms", "textures", "size"]);
    const { size = 32, ...rest } = desc;
    return native.bake("grade", { ...rest, width: size, height: size }, images("bake.grade", desc.textures));
  };
  lib.bake = Object.freeze({ texture, material, grade });

  const sky = ["shader", "uniforms", "textures", "panorama", "mode", "zenith", "horizon", "ground", "sunDirection", "sunColor", "sunIntensity", "ambient", "size", "irradianceSize", "reflectionsSize", "compress", "onDemand"];
  lib.defineSky = (key, desc) => {
    if (typeof key !== "string" || !key) fail("defineSky: expected (name, description)");
    const { size = 512, irradianceSize = 32, reflectionsSize = 128, panorama, compress, onDemand = false, ...rest } = checked("defineSky", desc, sky);
    if (rest.shader !== undefined && panorama !== undefined) fail("defineSky: a sky is a shader or a panorama, not both");
    const given = panorama !== undefined ? [["panorama", image("defineSky: panorama", panorama)]] : images("defineSky", rest.textures);
    const cube = (kind, edge, fields, inputs) => native.bake(kind, { ...fields, width: edge, height: edge }, inputs);
    const seen = cube("sky", size, rest, given);
    native.defineAsset(`${key}/sky`, packed(seen, compress), { onDemand });
    // The light of the sun's disc comes from the directional light that stands for it.
    const lit = rest.shader === undefined && panorama === undefined ? cube("sky", 256, { ...rest, sunIntensity: 0 }, given) : seen;
    native.defineAsset(`${key}/irradiance`, cube("irradiance", irradianceSize, {}, [["haniyaSky", lit.__nodeKey]]), { onDemand });
    native.defineAsset(`${key}/reflections`, packed(cube("reflections", reflectionsSize, {}, [["haniyaSky", lit.__nodeKey]]), compress), { onDemand });
    return Object.freeze({ key, __sky: key });
  };
}
