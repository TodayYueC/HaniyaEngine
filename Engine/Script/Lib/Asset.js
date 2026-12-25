// asset.*: project files as content nodes. Loading a file twice with the same options gives the same node.
(native, lib) => {
  "use strict";
  const loaded = new Map();
  const file = (op) => (path, options = {}) => {
    if (typeof path !== "string" || !path) throw new TypeError(`${op}: expected the path of a project file`);
    const { input = false, ...rest } = options;
    if (input && rest.key !== undefined) throw new TypeError(`${op}: ${path} is only an input, which has no key`);
    const wanted = JSON.stringify([op, path, Object.entries(rest).filter(([name, value]) => name !== "key" && value !== undefined).sort()]);
    const key = input ? wanted : (rest.key ?? path);  // An input has a name of the engine's own.
    const before = loaded.get(key);
    if (before?.wanted === wanted) return before.node;
    if (before) throw new Error(`${op}: "${key}" is already loaded in another way; give this one its own key`);
    const node = native[op](input ? { ...rest, path } : { ...rest, key, path });
    loaded.set(key, { wanted, node });
    return node;
  };
  lib.asset = Object.freeze({
    texture: file("asset.texture"), model: file("asset.model"), sound: file("asset.sound"), font: file("asset.font"),
    data: file("asset.data"),
  });
}
