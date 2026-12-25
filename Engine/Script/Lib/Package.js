// definePackage: what a package says about itself while a game runs, and what a saved world needs of it.
(native, lib) => {
  "use strict";
  const hooks = new Map(), known = ["state", "capture", "restore"];
  lib.definePackage = (name, about) => {
    if (typeof name !== "string" || typeof about !== "object" || about === null) throw new TypeError("definePackage: expected a name and an object with state, and capture and restore for one that keeps something");
    for (const key of Object.keys(about)) if (!known.includes(key)) throw new TypeError(`definePackage("${name}"): unknown ${key}; there are ${known.join(", ")}`);
    for (const key of known) if (about[key] !== undefined && typeof about[key] !== "function") throw new TypeError(`definePackage("${name}"): ${key} is no function`);
    if (!about.state) throw new TypeError(`definePackage("${name}"): state is missing; it says what the package is doing now, for whoever looks for a mistake`);
    if (!about.capture !== !about.restore) throw new TypeError(`definePackage("${name}"): capture and restore belong together`);
    if (hooks.has(name)) throw new TypeError(`definePackage: "${name}" is defined twice`);
    native.registerPackage(name);
    hooks.set(name, about);
  };
  // Entities have 64 bits, which JSON cannot hold as numbers.
  const plain = (key, value) => (typeof value === "bigint" ? String(value) : ArrayBuffer.isView(value) ? Array.from(value) : value);
  // So a question names one as an answer does: as text under the key "entity", wherever it stands.
  const asked = (value, key) => {
    if (key === "entity" && typeof value === "string") {
      if (!/^[0-9]+$/.test(value)) throw new TypeError(`"entity" is "${value}"; an entity is its number as text, as describe, query and answers of packages give it`);
      return BigInt(value);
    }
    if (typeof value === "object" && value !== null) for (const [k, each] of Object.entries(value)) value[k] = asked(each, k);
    return value;
  };
  native.packageAsker((name, question) => JSON.stringify(hooks.get(name).state(asked(question)) ?? null, plain));
  native.packages = hooks;
}
