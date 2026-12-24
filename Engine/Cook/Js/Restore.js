// What a static generator did to the variables of the project, so that it can be done again when its
// result comes from the cache: a list or a grid it keeps for the next one, a generator of random numbers.
(shared, capture) => {
  "use strict";
  const no = (why) => { throw { why }; };
  const isRandom = (v) => typeof v === "object" && v !== null && shared(Object.getPrototypeOf(v)) !== undefined && Object.getPrototypeOf(v).constructor?.name === "SeededRng";
  const parts = (v) => {
    if (v instanceof Map) return [...v].flat();
    if (v instanceof Set) return [...v];
    if (ArrayBuffer.isView(v)) return [v.buffer];
    const own = Object.getOwnPropertyDescriptors(v);
    return Reflect.ownKeys(own).flatMap((key) => [own[key].value, own[key].get, own[key].set]);
  };
  // Every object that can be reached from the values.
  const reach = (values, met = new Set()) => {
    const open = [...values];
    while (open.length) {
      const v = open.pop();
      if ((typeof v !== "object" && typeof v !== "function") || v === null || met.has(v) || shared(v) !== undefined) continue;
      met.add(v);
      open.push(...parts(v));
    }
    return met;
  };
  const kind = (v) => (Array.isArray(v) ? "array" : v instanceof Map ? "map" : v instanceof Set ? "set" : ArrayBuffer.isView(v) ? "view" : "object");
  return {
    // Before the generator runs.
    hold: (values) => ({ values, old: reach(values) }),
    // Afterwards: for each variable at `changed` whether it still holds the same object, and the text of its value.
    // Whatever is made again from text is another object, so nothing else may refer to what is inside.
    changes: ({ values, old }, now, changed) => {
      try {
        const others = reach(now.filter((_, i) => !changed.includes(i)));
        return changed.map((i) => {
          const value = now[i], isObject = typeof value === "object" && value !== null, same = isObject && value === values[i];
          if (isRandom(value)) return same ? { same, text: JSON.stringify(value.state) } : no("is another SeededRng");
          const inside = reach([value]);
          if (same) inside.delete(value), inside.delete(value.buffer);  // Of a typed array.
          for (const each of inside) {
            if (old.has(each) || others.has(each)) no("holds an object that was there before or that another variable holds too");
            if (typeof each.__nodeKey === "string" || typeof each.__component === "string") no("holds content");
            others.add(each);
          }
          const text = capture(value, true, false);
          return typeof text === "string" ? { same, text } : text;
        });
      } catch (error) {
        if (error && typeof error.why === "string") return error;
        throw error;
      }
    },
    // Makes an object what `value` is, without making it another object.
    fill: (target, value) => {
      if (isRandom(target)) return void (target.state = value);
      switch (kind(target)) {
        case "view": return void target.set(value);
        case "map": case "set": target.clear(); for (const each of value) kind(target) === "map" ? target.set(...each) : target.add(each); return;
        case "array": target.length = 0; for (const each of value) target.push(each); break;
        default:
          for (const key of Reflect.ownKeys(target)) delete target[key];
          Object.defineProperties(target, Object.getOwnPropertyDescriptors(value));
      }
      if (Object.isFrozen(value)) Object.freeze(target);
    },
  };
}
