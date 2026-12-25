// ctx.capture and ctx.restore: chosen entities as plain values that JSON can hold, and back.
(native, lib) => {
  "use strict";
  const nameOf = (component) => {
    const name = typeof component === "string" ? component : component?.__component;
    if (typeof name !== "string") throw new TypeError("expected components, as defineComponent returns them");
    return name;
  };
  // Handles of resources mean something in this run only; what the resource was made from does in every one.
  const handles = { mesh: 0, material: 1, materials: 1 };

  const capture = function (which, components, options = {}) {
    if (!Array.isArray(which) || !which.length || !Array.isArray(components)) throw new TypeError("capture: expected ([components that mark the entities] or [entities], [components to keep])");
    const names = components.map(nameOf), lost = [];
    const entities = [];
    if (typeof which[0] === "bigint") entities.push(...which);
    else this.query(which, (batch) => { for (const entity of batch.entities) entities.push(entity); });
    const index = new Map(entities.map((entity, i) => [entity, i]));
    const pointer = (entity, what) => {
      if (entity === 0n || !this.alive(entity)) return null;
      if (index.has(entity)) return index.get(entity);
      const placed = native.placeOf(entity);
      if (placed?.object) return placed;
      lost.push(`${what} is an entity that is not captured`);
      return null;
    };
    const resource = (kind, handle, what) => {
      if (handle === 0n) return null;
      const made = native.sourceOf(kind, handle);
      if (!made) lost.push(`${what} was made while the game ran, not from an asset`);
      return made;
    };
    const saved = entities.map((entity, i) => {
      const at = (what) => `entities[${i}].${what}`;
      const out = { ...native.placeOf(entity), components: {} };
      const parent = this.parent(entity);
      out.parent = parent === null ? null : pointer(parent, at("parent"));
      for (const name of names) {
        const value = this.get(entity, name);
        if (!value) continue;
        const pointers = native.entityFields(name);
        let whole = true;
        for (const field of Object.keys(value)) {
          const what = at(`${name}.${field}`);
          if (pointers.includes(field)) value[field] = pointer(value[field], what);
          else if (ArrayBuffer.isView(value[field])) value[field] = Array.from(value[field]);  // JSON has no other lists.
          else if (name === "core.MeshInstance" && field in handles) {
            const before = lost.length;
            value[field] = Array.isArray(value[field]) ? value[field].map((h) => resource(1, h, what)) : resource(handles[field], value[field], what);
            whole &&= lost.length === before;
          }
        }
        if (whole) out.components[name] = value;  // Half a picture would be drawn wrong.
      }
      return out;
    });
    const state = { components: names, entities: saved, lost };
    if (options.random) state.random = native.randomState();
    if (options.packages) {
      state.packages = {};
      for (const [name, hooks] of native.packages)
        if (hooks.capture) state.packages[name] = hooks.capture(this, (entity) => pointer(entity, `packages["${name}"]`));
    }
    return state;
  };

  const restore = function (state, options = {}) {
    if (!Array.isArray(state?.entities) || !Array.isArray(state.components)) throw new TypeError("restore: expected what ctx.capture returned");
    const lost = [];
    const placed = (at) => this.sceneObject(at.object, at.member);
    const made = state.entities.map((saved, i) => {
      if (!saved.object) return { entity: this.spawn(saved.member ? { member: saved.member } : undefined), fresh: true };
      const entity = placed(saved);
      if (!entity) lost.push(`entities[${i}]: the scene has no ${saved.object}${saved.member ? "/" + saved.member : ""} any more`);
      return { entity, fresh: false };
    });
    const pointer = (to, what) => {
      if (to === null || to === undefined) return 0n;
      const entity = typeof to === "number" ? made[to]?.entity : placed(to);
      if (!entity) lost.push(`${what}: what it stood for is gone`);
      return entity ?? 0n;
    };
    // First of all, so that what stays is no longer below something that goes.
    const moved = [];
    state.entities.forEach((saved, i) => {
      const { entity, fresh } = made[i];
      if (!entity || saved.parent === undefined) return;
      const parent = pointer(saved.parent, `entities[${i}].parent`), now = fresh ? 0n : this.parent(entity) ?? 0n;
      if (parent === now) return;
      if (now !== 0n) this.setParent(entity, null);  // Two that swapped places would be below each other for a moment.
      if (parent !== 0n) moved.push([entity, parent]);
    });
    for (const [entity, parent] of moved) this.setParent(entity, parent);
    if (options.replace) {
      const kept = new Set(made.map((m) => m.entity));
      const others = [];
      this.query(options.replace, (batch) => { for (const entity of batch.entities) if (!kept.has(entity)) others.push(entity); });
      // Destroying an entity destroys those below it, up to one that stays, which has its own parent again.
      const gone = new Set(others);
      const under = (entity) => { for (let up = this.parent(entity); up !== null && !kept.has(up); up = this.parent(up)) if (gone.has(up)) return true; return false; };
      for (const entity of others.filter((e) => !under(e))) this.destroy(entity);
    }
    state.entities.forEach((saved, i) => {
      const { entity, fresh } = made[i];
      if (!entity) return;
      const at = (what) => `entities[${i}].${what}`;
      for (const name of state.components) {
        const has = !fresh && this.has(entity, name), given = saved.components[name];
        if (name === "core.Transform") {
          if (given) this.setTransform(entity, given);
          continue;
        }
        if (has) this.remove(entity, name);
        if (!given) continue;
        const known = native.fieldNames(name), pointers = native.entityFields(name);
        const value = {};
        for (const [field, saves] of Object.entries(given)) {
          const what = at(`${name}.${field}`);
          if (known && !known.includes(field)) throw new Error(`restore: ${what}: the component has no such field now; change the state to fit before restoring it`);
          if (pointers.includes(field)) value[field] = pointer(saves, what);
          else if (name === "core.MeshInstance" && field in handles) {
            const resource = (from) => from === null ? 0n : native.resourceOf(handles[field], from.asset, from.index);
            value[field] = Array.isArray(saves) ? saves.map(resource) : resource(saves);
          } else value[field] = saves;
        }
        this.add(entity, name, value);
      }
    });
    if (state.random) native.setRandomState(state.random);
    for (const [name, value] of Object.entries(state.packages ?? {})) {
      const hooks = native.packages.get(name);
      if (!hooks?.restore) lost.push(`packages["${name}"]: this game has no such package`);
      else hooks.restore(this, value, (saved) => { const entity = pointer(saved, `packages["${name}"]`); return entity === 0n ? null : entity; });
    }
    return { entities: made.map((m) => m.entity), lost };
  };
  native.context({ capture, restore });
}
