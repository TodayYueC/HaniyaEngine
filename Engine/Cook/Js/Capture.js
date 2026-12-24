// Turns the value of a variable into text while a project's modules load for the build. With `literal`
// the text is JavaScript that makes the value again; without, it only tells values apart and large
// arrays count by their digest. What cannot be told is an object with the reason: { why }.
// `shared` names what every module can reach without the project, such as "Math.sin"; what changes there is followed apart.
(sha256, shared) => (value, literal, functions) => {
  "use strict";
  const no = (why) => { throw { why }; };
  const open = new Set(), met = new Map();
  const isRef = (v) => typeof v.__nodeKey === "string" || typeof v.__component === "string";
  // A function or class straight from the source, unless something was put in it or taken away later.
  const source = (f) => {
    if (Reflect.ownKeys(f).some((key) => key !== "length" && key !== "name" && key !== "prototype")) no("holds a function that was given properties while loading");
    return Function.prototype.toString.call(f);
  };
  const code = (f) => {
    const kinds = [() => {}, async () => {}, function* () {}, async function* () {}].map((each) => Object.getPrototypeOf(each));
    const plain = [...kinds, Object.prototype, ...kinds.slice(2).map((each) => each.prototype)];
    const all = source(f), own = Object.getOwnPropertyDescriptor(f, "prototype")?.value, members = [];
    if (!plain.includes(Object.getPrototypeOf(f)) || (own && !plain.includes(Object.getPrototypeOf(own)))) no("has another prototype");
    for (const key of own ? Reflect.ownKeys(own) : []) {
      const member = Object.getOwnPropertyDescriptor(own, key);
      for (const part of ["value", "get", "set"]) {
        if (!Object.hasOwn(member, part) || member[part] === undefined || (key === "constructor" && member[part] === f)) continue;
        if (typeof member[part] !== "function" || !all.includes(source(member[part]))) no(`had its member ${String(key)} changed while loading`);
        members.push(`${part} ${String(key)}`);
      }
    }
    return `function ${all}{${members.join()}}`;
  };
  const list = (v) => {
    const out = [];
    for (let i = 0; i < v.length; i++) {
      if (!(i in v)) no("has an empty place in an array");
      out.push(text(v[i]));
    }
    return out.join(",");
  };
  const text = (v) => {
    switch (typeof v) {
      case "undefined": return "void 0";
      case "boolean": return String(v);
      case "number": return Object.is(v, -0) ? "-0" : v === Infinity ? "1/0" : v === -Infinity ? "-1/0" : v !== v ? "0/0" : String(v);
      case "bigint": return `${v}n`;
      case "string": return JSON.stringify(v);
      case "symbol": return no("holds a symbol");
      case "function":
        if (literal) no("holds a function");
        if (shared(v)) return `shared ${shared(v)}`;
        if (!functions) no("holds a function made while loading");
        return code(v);
    }
    if (v === null) return "null";
    if (!literal && shared(v)) return `shared ${shared(v)}`;
    if (open.has(v)) no("refers to itself");
    if (literal && !isRef(v)) {
      if (met.has(v)) no("holds the same object twice");
      met.set(v, true);
    }
    open.add(v);
    const out = object(v);
    open.delete(v);
    return out;
  };
  const object = (v) => {
    if (ArrayBuffer.isView(v)) {
      const name = Object.prototype.toString.call(v).slice(8, -1);
      if (name === "DataView") no("holds a DataView");
      if (literal) return `new ${name}([${Array.from(v, text).join(",")}])`;
      return `${name}(${v.length} ${sha256(v)})`;
    }
    const proto = Object.getPrototypeOf(v);
    if (Array.isArray(v)) {
      if (Reflect.ownKeys(v).length !== v.length + 1 || proto !== Array.prototype) no("holds an array with other properties");
      const all = `[${list(v)}]`;
      return Object.isFrozen(v) ? `Object.freeze(${all})` : all;
    }
    if ((v instanceof Map || v instanceof Set || v instanceof RegExp) && Reflect.ownKeys(v).length !== (v instanceof RegExp ? 1 : 0)) no("was given properties");
    if (proto === Map.prototype) return `new Map([${[...v].map(([key, item]) => `[${text(key)},${text(item)}]`).join(",")}])`;
    if (proto === Set.prototype) return `new Set([${[...v].map(text).join(",")}])`;
    if (proto === RegExp.prototype && v.lastIndex === 0) return String(v);
    if (!literal && proto?.constructor?.name === "SeededRng" && shared(proto) && !Reflect.ownKeys(v).length) return `SeededRng(${v.state})`;
    if (proto !== Object.prototype && proto !== null) no(`holds an object of class ${v.constructor?.name || "?"}`);
    const fields = [];
    for (const key of Reflect.ownKeys(v)) {
      if (typeof key === "symbol") no("holds a symbol");
      const own = Object.getOwnPropertyDescriptor(v, key);
      if (!("value" in own) || !own.enumerable) no(`has the special property ${key}`);
      fields.push(`${key === "__proto__" ? '["__proto__"]' : JSON.stringify(key)}:${text(own.value)}`);
    }
    const all = proto === null ? `Object.assign(Object.create(null),{${fields.join(",")}})` : `{${fields.join(",")}}`;
    return Object.isFrozen(v) ? `Object.freeze(${all})` : all;
  };
  try {
    return text(value);
  } catch (error) {
    if (error && typeof error.why === "string") return { why: error.why };
    throw error;
  }
}
