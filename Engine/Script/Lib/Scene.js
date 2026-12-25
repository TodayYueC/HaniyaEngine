// defineMaterial and defineScene: content that a build makes once, declared like objects of a scene graph.
(native, lib) => {
  "use strict";
  const isNode = (v) => typeof v === "object" && v !== null && typeof v.__nodeKey === "string";
  const fail = (what) => { throw new TypeError(what); };
  // Content without a name of its own is not part of a game, so it gets one from what shows it first.
  const named = (node, key) => native.name(key, node);

  const roles = {
    baseTexture: "baseColor", normalTexture: "normal", metallicRoughnessTexture: "metallicRoughness", occlusionTexture: "occlusion", emissiveTexture: "emissive",
    specularTexture: "specular", specularColorTexture: "specularColor", clearcoatTexture: "clearcoat", clearcoatRoughnessTexture: "clearcoatRoughness", clearcoatNormalTexture: "clearcoatNormal",
    sheenColorTexture: "sheenColor", sheenRoughnessTexture: "sheenRoughness", anisotropyTexture: "anisotropy", iridescenceTexture: "iridescence", iridescenceThicknessTexture: "iridescenceThickness",
  };
  const material = (desc, key) => {
    if (isNode(desc)) return desc;
    if (typeof desc !== "object" || desc === null) fail(`material "${key}": expected a material description`);
    const plain = { ...desc }, textures = [];
    // The image goes its own way; what is left says how it is read.
    const slot = (value, name, ofShader, where) => {
      const image = isNode(value) ? value : value?.texture;
      if (!isNode(image)) fail(`material "${key}": ${where} takes an image, as asset.texture, gen.image or defineAsset return it`);
      textures.push([name, ofShader, named(image, `${key}/${name}`).__nodeKey]);
      return isNode(value) ? { texture: 0n } : { ...value, texture: 0n };
    };
    for (const [field, role] of Object.entries(roles)) if (plain[field] !== undefined && plain[field] !== null) plain[field] = slot(plain[field], role, false, field);
    if (plain.textures) plain.textures = Object.fromEntries(Object.entries(plain.textures).map(([name, value]) => [name, slot(value, name, true, `textures.${name}`)]));
    if (plain.from !== undefined) fail(`material "${key}": from takes a material of a running game; spread the description instead: { ...other, roughness: 1 }`);
    return native.material(plain, textures);
  };
  lib.defineMaterial = (key, desc, options) => {
    native.begin(!!options?.onDemand);
    return typeof desc === "function"
      ? native.defineThrough((make, generator) => material(make(generator), key), key, desc, options)
      : native.defineAsset(key, material(desc, key), options);
  };

  class SceneNode {
    #scene; #names = new Map();
    constructor(scene, key, parent, desc) {
      this.#scene = scene;
      Object.assign(this, { position: [0, 0, 0], rotation: [0, 0, 0, 1], scale: 1, components: [] }, desc);
      this.components = [...this.components];
      Object.defineProperties(this, { key: { value: key, enumerable: true }, parent: { value: parent, enumerable: true }, __member: { value: key } });
    }
    add(name, desc = {}) {
      if (typeof name !== "string" || !name || name.includes("/")) fail(`expected a name without "/" for an object of ${this.#scene.key}`);
      if (typeof desc !== "object" || desc === null || isNode(desc)) fail(`${name}: expected a description such as { mesh, material, position }`);
      // The first of a name keeps it; others are numbered in the order they come.
      const before = this.#names.get(name) ?? 0;
      this.#names.set(name, before + 1);
      const own = before ? `${name}#${before + 1}` : name;
      if (before && this.#names.has(own)) fail(`${own} is already the name of an object`);
      const node = new SceneNode(this.#scene, this.key ? `${this.key}/${own}` : own, this.key ? this : null, desc);
      this.#scene.objects.push(node);
      this.#scene.places.push(native.here());
      return node;
    }
    with(component, data = {}) {
      this.components.push([component, data]);
      return this;
    }
  }

  const known = new Set(["key", "parent", "position", "rotation", "scale", "components", "mesh", "model", "material", "materials", "tint", "params", "layers", "castShadows",
    "pickable", "visible", "light", "lens", "canvas"]);
  const core = { "core.Light": "light", "core.Lens": "lens", "core.Canvas": "canvas" };
  const record = (scene, assets, indices) => (node, index) => {
    const where = `${scene.key}: ${node.key}`;
    for (const name of Object.keys(node)) if (!known.has(name)) fail(`${where} has no ${name}; components go to node.with(Component, data)`);
    const asset = (value, what, make) => {
      const content = typeof value === "string" ? { __nodeKey: value } : make(value);
      if (!isNode(content)) fail(`${where}: ${what} takes content, as gen.*, asset.* or defineAsset return it`);
      const { __nodeKey: key } = named(content, `${scene.key}/${node.key}.${what}`);
      if (!assets.has(key)) assets.set(key, assets.size);
      return assets.get(key);
    };
    const shape = (value) => (isNode(value) ? value : value?.positions ? native.mesh(value) : value);
    const look = (what) => (value) => material(value, `${scene.key}/${node.key}.${what}`);
    const out = { key: node.key, parent: node.parent ? indices.get(node.parent) : -1, location: scene.places[index], look: {}, components: [], materials: [] };
    out.transform = { position: node.position, rotation: node.rotation, scale: typeof node.scale === "number" ? [node.scale, node.scale, node.scale] : node.scale };
    if (node.mesh !== undefined) out.mesh = asset(node.mesh, "mesh", shape);
    if (node.model !== undefined) out.model = asset(node.model, "model", shape);
    if (node.material !== undefined) out.materials = [asset(node.material, "material", look("material"))];
    else if (node.materials !== undefined) out.materials = [...node.materials].map((m, i) => asset(m, `material${i}`, look(`material${i}`)));
    for (const name of ["tint", "params", "layers", "castShadows", "pickable"]) if (node[name] !== undefined) out.look[name] = node[name];
    for (const name of ["visible", "light", "lens", "canvas"]) if (node[name] !== undefined) out[name] = node[name];
    for (const [component, data] of node.components) {
      const name = component?.name;
      if (core[name]) out[core[name]] = data ?? {};
      else if (name === "core.Transform" || name === "core.MeshInstance") fail(`${where}: give position, rotation, scale, mesh and material to the object itself`);
      else out.components.push([name, data ?? {}]);
    }
    return out;
  };
  const run = (options, key) => (build, generator) => {
    const scene = { key, objects: [], places: [] };
    build(new SceneNode(scene, "", null, {}), generator);
    native.begin(!!options?.onDemand);
    const assets = new Map(), indices = new Map(scene.objects.map((node, i) => [node, i]));
    const records = scene.objects.map(record(scene, assets, indices));
    return native.scene([...assets.keys()], records, options?.place !== false && !options?.onDemand);
  };
  lib.defineScene = (key, build, options) => {
    if (typeof build !== "function") fail("defineScene: expected (name, scene => { scene.add(...) })");
    if (options?.onDemand && options.place) fail(`defineScene "${key}": a scene on demand is not there from the start, so it cannot be placed by itself; open it with ctx.scenes`);
    return native.defineThrough(run(options, key), key, build, options, true);
  };
}
