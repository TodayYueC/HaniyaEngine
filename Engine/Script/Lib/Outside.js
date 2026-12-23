// ctx.files and ctx.tasks: what is asked of the world outside the game, and what has come of it. The host calls `arrived` between steps.
(native, lib) => {
  "use strict";
  // By id, called with what arrives for it: kind 0 is done, 1 failed and 2 news, of which there can be more.
  const waiting = (native.waiting = new Map());
  const DONE = 0, FAILED = 1;
  let settle;
  class Pending {
    #id; #valueOf;
    constructor(id, valueOf) {
      this.#id = id;
      this.#valueOf = valueOf;
      this.state = "waiting";
      if (id !== undefined) waiting.set(id, (...arrival) => settle(this, ...arrival));
    }
    static settled(value) {
      return Object.assign(new Pending(), { state: "done", value });
    }
    cancel() {
      if (this.state !== "waiting") return;
      native.cancel(this.#id);
      settle(this, FAILED, "cancelled", "cancel was called");
    }
    static {
      settle = (pending, kind, code, text, data) => {
        waiting.delete(pending.#id);
        if (kind === DONE) pending.value = pending.#valueOf(text, data);
        else pending.error = Object.freeze({ code, message: text });
        pending.state = kind === DONE ? "done" : "failed";
      };
    }
  }
  native.Pending = Pending;
  native.arrived((id, kind, code, text, data) => waiting.get(id)?.(kind, code, text, data));

  const files = Object.freeze({
    read: (path) => new Pending(native.file("read", path), (text, data) => new Uint8Array(data)),
    readText: (path) => new Pending(native.file("read", path), (text, data) => native.textOf(data)),
    write: (path, data) => new Pending(native.file("write", path, data), () => undefined),
    list: (folder = "") => new Pending(native.file("list", folder), (text) => JSON.parse(text)),
    remove: (path) => new Pending(native.file("remove", path), () => undefined),
  });

  class Task {
    constructor(name) {
      this.name = name;
      Object.freeze(this);
    }
  }
  lib.defineTask = (name, run) => {
    if (typeof name !== "string" || !name || typeof run !== "function") throw new TypeError("defineTask: expected a name and a function");
    native.defineTask(name, run);
    return new Task(name);
  };
  lib.transfer = (value, buffers) => {
    for (const buffer of buffers) native.move(buffer);
    return value;
  };
  const tasks = Object.freeze({
    run(task, input) {
      if (!(task instanceof Task)) throw new TypeError("tasks.run: expected what defineTask returned");
      return new Pending(native.startTask(task.name, input), (text, data) => data);
    },
  });
  native.context({ files, tasks });
}
