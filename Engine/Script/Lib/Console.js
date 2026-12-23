// console: shows objects as they are written in code instead of as [object Object].
(native) => {
  "use strict";
  const MOST = 100;  // Entries of a typed array; the rest are counted.
  const shown = (key, value) => {
    if (typeof value === "bigint") return `${value}n`;
    if (typeof value === "function") return `[function ${value.name}]`;
    if (value instanceof Error) return `${value.name}: ${value.message}`;
    if (value instanceof Map || value instanceof Set) return [...value];
    if (ArrayBuffer.isView(value) && !(value instanceof DataView)) {
      const first = Array.from(value.subarray(0, MOST));
      return value.length > MOST ? [...first, `${value.length - MOST} more`] : first;
    }
    return value;
  };
  const line = (value) => {
    if (value instanceof Error) return `${value.name}: ${value.message}\n${value.stack}`.trimEnd();
    if (typeof value !== "object" || value === null) return typeof value === "function" ? shown("", value) : String(value);
    try {
      return JSON.stringify(value, shown);
    } catch (e) {  // It contains itself.
      return `{${Object.keys(value).join(", ")}} (${e.message})`;
    }
  };
  const print = (level) => (...values) => native.print(level, values.map(line).join(" "));
  globalThis.console = Object.freeze({ log: print("log"), info: print("log"), debug: print("log"), warn: print("warn"), error: print("error") });
}
