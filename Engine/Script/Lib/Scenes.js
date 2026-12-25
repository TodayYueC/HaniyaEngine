// ctx.scenes: the scenes in the world.
(native, lib) => {
  "use strict";
  const known = new Map();  // By id, so that a script always sees the same object for a scene.
  const fromId = Symbol();
  class OpenScene {
    #id;
    constructor(key, id) {
      if (key !== fromId) throw new TypeError("scenes are opened with ctx.scenes.open");
      this.#id = id;
      Object.defineProperty(this, "name", { value: native.sceneName(id), enumerable: true });
    }
    static idOf(scene) {
      if (!(scene instanceof OpenScene)) throw new TypeError("scenes.open: replace takes what ctx.scenes.open returned, a list of those, or \"all\"");
      return scene.#id;
    }
    get state() { return native.sceneState(this.#id); }
    get progress() { return native.sceneProgress(this.#id); }
    get error() {
      const message = native.sceneError(this.#id);
      return message === undefined ? undefined : { message };
    }
    get root() { return native.sceneRoot(this.#id); }
    object(path) { return native.sceneObjectAt(this.#id, path); }
    close() { native.closeScene(this.#id); }
  }
  const byId = (id) => {
    if (!known.has(id)) known.set(id, new OpenScene(fromId, id));
    return known.get(id);
  };
  native.context({ scenes: Object.freeze({
    open(scene, options = {}) {
      const { replace, ...place } = options;
      if (typeof place.scale === "number") place.scale = [place.scale, place.scale, place.scale];
      const gone = replace === undefined ? [] : replace === "all" ? true : (Array.isArray(replace) ? replace : [replace]).map(OpenScene.idOf);
      return byId(native.openScene(scene, place, gone));
    },
    get all() {
      const ids = native.sceneIds();
      for (const id of known.keys()) if (!ids.includes(id)) known.delete(id);
      return ids.map(byId);
    },
  }) });
}
