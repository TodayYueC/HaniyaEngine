// defineTest and the object tests receive. The host resumes one test between steps; see Testing.cpp.
(native, lib) => {
  "use strict";
  lib.defineTest = (name, options, run) => {
    if (typeof options === "function") [options, run] = [{}, options];
    if (typeof name !== "string" || !name || options === null || typeof options !== "object" || typeof run !== "function")
      throw new TypeError("defineTest: expected a name, options if any, and a function*(t)");
    const { maxSteps = 0, arguments: given = [] } = options;
    if (options.maxSteps !== undefined && !(Number.isSafeInteger(maxSteps) && maxSteps > 0)) throw new RangeError("defineTest: maxSteps is a number of steps from 1");
    if (!Array.isArray(given) || given.some((each) => typeof each !== "string")) throw new TypeError("defineTest: arguments is a list of strings");
    native.registerTest(name, run, maxSteps, given);
  };

  // Values as JSON can hold them.
  const plain = (v) => {
    if (typeof v === "bigint") return `${v}`;
    if (typeof v === "number") return Number.isFinite(v) ? v : `${v}`;
    if (v === undefined || typeof v === "function" || typeof v === "symbol") return `${String(v)}`;
    if (v === null || typeof v !== "object") return v;
    if (Array.isArray(v) || ArrayBuffer.isView(v)) return Array.from(v, plain);
    return Object.fromEntries(Object.entries(v).map(([key, value]) => [key, plain(value)]));
  };
  class Failure extends Error {
    constructor(object, what, expected, actual) {
      super(what);
      this.test = { object, what, expected: plain(expected), actual: plain(actual) };
    }
  }
  const isList = (v) => Array.isArray(v) || (ArrayBuffer.isView(v) && !(v instanceof DataView));
  // The path of the first difference, or null. An expected object names only the fields that matter.
  const difference = (expected, actual, tolerance, path) => {
    if (typeof expected === "number" && typeof actual === "number")
      return Object.is(expected, actual) || Math.abs(expected - actual) <= tolerance ? null : { path, expected, actual };
    if (isList(expected)) {
      if (!isList(actual) || actual.length !== expected.length) return { path, expected, actual };
      for (let i = 0; i < expected.length; i++)
        if (difference(expected[i], actual[i], tolerance, path)) return { path, expected, actual };
      return null;
    }
    if (expected !== null && typeof expected === "object") {
      if (actual === null || typeof actual !== "object") return { path, expected, actual };
      for (const key of Object.keys(expected)) {
        const found = difference(expected[key], actual[key], tolerance, path ? `${path}.${key}` : key);
        if (found) return found;
      }
      return null;
    }
    return expected === actual ? null : { path, expected, actual };
  };

  const mouseButtons = ["left", "middle", "right", "x1", "x2"];
  const axes = ["leftX", "leftY", "rightX", "rightY", "leftTrigger", "rightTrigger"];
  const deep = 1e-4;  // Components store 32-bit numbers.

  class Test {
    ctx = null;
    #ops = [];
    #after = [];
    #held = new Map();
    #taps = new Map();
    #padUsed = false;

    get step() { return Number(this.ctx.tick); }

    // Input
    #set(input, value, into) {
      if (typeof input !== "string") throw new TypeError("expected an action name or an input such as \"key:KeyW\"");
      if (!input.includes(":")) {
        if (native.actions.length && !native.actions.includes(input))
          throw new Error(`no action "${input}"; project.haniya has ${native.actions.join(", ")}`);
        this.#ops.push({ op: "action", name: input, value });
        if (into === this.#taps) this.#after.push({ op: "action", name: input, value: 0 });
        return;
      }
      native.checkInput(input);
      if (!/^(key|pad):|^mouse:(left|middle|right|x1|x2)$/.test(input))
        throw new Error(`"${input}" is a movement; use t.mouse, t.wheel or t.input`);
      if (value) into.set(input, value);
      else this.#held.delete(input);
      this.#dirty = true;
    }
    #dirty = false;
    #state(controls) {
      const names = (device) => [...controls.keys()].filter((n) => n.startsWith(device)).map((n) => n.slice(device.length));
      const pad = names("pad:");
      this.#padUsed ||= pad.length > 0;
      const op = { op: "input", keysDown: names("key:"), mouseDown: names("mouse:").map((n) => mouseButtons.indexOf(n) + 1) };
      if (this.#padUsed)
        op.gamepads = [{ name: "Test", axes: axes.map((n) => controls.get(`pad:${n}`) ?? 0), buttons: pad.filter((n) => !axes.includes(n)).map((n) => native.padButtons.indexOf(n)) }];
      return op;
    }
    hold(input, value = 1) { this.#set(input, value, this.#held); }
    release(input) { this.#set(input, 0, this.#held); }
    press(input, value = 1) { this.#set(input, value, this.#taps); }
    mouse(x, y) { this.#ops.push({ op: "input", mouse: [x, y] }); }
    wheel(y, x = 0) { this.#ops.push({ op: "input", wheel: [x, y] }); }
    type(text) { this.#ops.push({ op: "input", text }); }
    input(state) { this.#ops.push({ ...state, op: "input" }); }
    _turn() {
      if (this.#dirty) this.#ops.push(this.#state(new Map([...this.#held, ...this.#taps])));
      if (this.#dirty && this.#taps.size) this.#after.push(this.#state(this.#held));
      const turn = { ops: this.#ops, after: this.#after };
      this.#ops = [];
      this.#after = [];
      this.#taps.clear();
      this.#dirty = false;
      return turn;
    }

    // The world
    find(member) { return native.findMember(member); }
    get(entity, component) { return this.ctx.get(entity, component); }

    // Checks
    check(entity, component, expected, tolerance = deep) {
      const found = difference(expected, this.ctx.get(entity, component), tolerance, component.name);
      if (found) throw new Failure(native.nameOf(entity), found.path, found.expected, found.actual);
    }
    equal(actual, expected, what = "value") {
      const found = difference(expected, actual, 0, "");
      if (found) throw new Failure(null, found.path ? `${what}.${found.path}` : what, found.expected, found.actual);
    }
    near(actual, expected, tolerance, what = "value") {
      const found = difference(expected, actual, tolerance, "");
      if (found) throw new Failure(null, `${found.path ? `${what}.${found.path}` : what} (within ${tolerance})`, found.expected, found.actual);
    }
    ok(value, what = "value") { if (!value) throw new Failure(null, what, true, value); }
    fail(what) { throw new Failure(null, what, "not to be reached", "reached"); }
    *until(condition, steps = 600, what = "the condition") {
      for (let i = 0; i < steps; i++) {
        if (condition(this.ctx)) return i;
        yield 1;
      }
      if (condition(this.ctx)) return steps;
      throw new Failure(null, `${what} within ${steps} steps`, true, false);
    }
  }

  // The first place in the project's own code.
  const placeOf = (error) => {
    for (const line of String(error.stack ?? "").split("\n")) {
      const place = line.match(/\(([^()]+)\)\s*$/)?.[1] ?? line.match(/at (\S+)\s*$/)?.[1];
      if (place && place !== "native" && !place.startsWith("@haniya/engine")) return place;
    }
    return "";
  };

  let test = null, steps = null;
  native.testDriver((run, ctx, answer, fresh) => {
    try {
      if (fresh) {
        test = new Test();
        test.ctx = ctx;
        const made = run(test);
        steps = typeof made?.next === "function" ? made : null;
        if (!steps) return JSON.stringify({ done: true });
      }
      test.ctx = ctx;
      const { value, done } = steps.next(answer);
      if (done) return JSON.stringify({ done: true });
      if (value !== null && typeof value === "object") {
        if (typeof value.op !== "string") throw new TypeError("yield a number of steps, or a request such as { op: \"capture\", path: \"a.png\" }");
        return JSON.stringify({ request: value, ...test._turn() });
      }
      const count = value ?? 1;
      if (!Number.isInteger(count) || count < 1) throw new RangeError(`yield: expected a number of steps from 1, not ${count}`);
      return JSON.stringify({ steps: count, ...test._turn() });
    } catch (error) {
      if (!(error instanceof Failure)) throw error;
      return JSON.stringify({ failed: { ...error.test, location: placeOf(error) } });
    }
  });
}
