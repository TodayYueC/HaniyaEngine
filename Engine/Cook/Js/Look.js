// Whether a variable changed: the text of its value, never refused. It starts with "?" when parts of
// the value are out of sight, such as variables a function closes over or private fields.
(sha256) => (value, functions) => {
  "use strict";
  const met = new Map();
  let unsure = false;
  const fields = (v) => Reflect.ownKeys(v).map((key) => {
    const own = Object.getOwnPropertyDescriptor(v, key);
    if ("value" in own) return `${String(key)}:${text(own.value)}`;
    unsure = true;
    return `${String(key)}:accessor`;
  }).join(",");
  const text = (v) => {
    switch (typeof v) {
      case "string": return JSON.stringify(v);
      case "bigint": return `${v}n`;
      case "number": return Object.is(v, -0) ? "-0" : String(v);
      case "object": if (v !== null) break;
      // falls through
      case "undefined": case "boolean": case "symbol": return String(v);
    }
    if (met.has(v)) return `#${met.get(v)}`;
    met.set(v, met.size);
    if (typeof v === "function") {
      const code = Function.prototype.toString.call(v);
      if (!functions && !code.includes("[native code]")) unsure = true;
      const own = Reflect.ownKeys(v).filter((key) => key !== "length" && key !== "name" && key !== "prototype");
      const made = Object.getOwnPropertyDescriptor(v, "prototype")?.value;  // Members of a class may change.
      const members = !made ? [] : Reflect.ownKeys(made).filter((key) => key !== "constructor").map((key) => {
        const member = Object.getOwnPropertyDescriptor(made, key);
        return `${String(key)}=${["value", "get", "set"].map((part) => Object.hasOwn(member, part) ? text(member[part]) : "").join()}`;
      });
      return `function ${code}{${members.join()}}{${own.map((key) => `${String(key)}:${text(Object.getOwnPropertyDescriptor(v, key).value)}`).join(",")}}`;
    }
    if (ArrayBuffer.isView(v)) return `${Object.prototype.toString.call(v)}${v.length} ${sha256(v)}`;
    if (v instanceof Map) return `Map{${[...v].map(([key, item]) => `${text(key)}=>${text(item)}`).join(",")}}`;
    if (v instanceof Set) return `Set{${[...v].map(text).join(",")}}`;
    if (v instanceof Date) return `Date(${v.getTime()})`;
    if (v instanceof RegExp) return `${v}@${v.lastIndex}`;
    const proto = Object.getPrototypeOf(v), make = proto === null || proto === Object.prototype || Array.isArray(v) ? undefined : v.constructor;
    if (make?.name === "SeededRng") return `SeededRng(${v.state})`;
    if (make) {
      const code = typeof make === "function" ? Function.prototype.toString.call(make) : "";
      if (code.includes("#") || code.includes("[native code]")) unsure = true;
    }
    return `${make?.name ?? ""}${Array.isArray(v) ? "[]" : ""}{${fields(v)}}`;
  };
  const out = text(value);
  return (unsure ? "?" : "") + out;
}
