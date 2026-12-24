// ctx.assets: content that comes into memory while the game runs.
(native, lib) => {
  "use strict";
  const { Pending } = native;
  const underway = new Map();  // By asset, those that wait for it.
  const list = (assets) => (Array.isArray(assets) ? assets : [assets]).flatMap((asset) => native.assetParts(asset));

  class Loading {
    #parts;
    constructor(keys) {
      this.#parts = keys.map((key) => {
        const id = native.loadAsset(key);
        if (!id) return Pending.settled();
        const part = new Pending(id, () => {
          underway.get(key).delete(part);
        });
        if (!underway.has(key)) underway.set(key, new Set());
        underway.get(key).add(part);
        return part;
      });
    }
    get state() {
      const states = this.#parts.map((part) => part.state);
      return states.includes("failed") ? "failed" : states.includes("waiting") ? "waiting" : "done";
    }
    get error() { return this.#parts.find((part) => part.state === "failed")?.error; }
    get value() { return undefined; }
    get progress() {
      return this.#parts.length ? this.#parts.filter((part) => part.state === "done").length / this.#parts.length : 1;
    }
    cancel() { for (const part of this.#parts) part.cancel(); }
  }
  native.context({ assets: Object.freeze({
    load: (assets) => new Loading(list(assets)),
    unload(assets) {
      for (const key of list(assets)) {
        native.unloadAsset(key);
        for (const part of underway.get(key) ?? []) part.cancel();
        underway.delete(key);
      }
    },
    loaded: (asset) => native.assetParts(asset).every((key) => native.assetLoaded(key)),
  }) });
}
