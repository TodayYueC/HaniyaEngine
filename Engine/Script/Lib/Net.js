// ctx.net: requests and connections to other computers. What comes from them is kept until the game reads it with receive().
(native, lib) => {
  "use strict";
  const FAILED = 1, NEWS = 2, ALL = 0;
  const { waiting, Pending } = native;
  const content = (code, data) => (code === "text" ? native.textOf(data) : new Uint8Array(data));

  class HttpResponse {
    constructor(about, data) {
      const { status, url, headers } = JSON.parse(about);
      this.status = status;
      this.ok = status >= 200 && status < 300;
      this.url = url;
      this.headers = Object.create(null);
      for (const [name, value] of headers) this.headers[name] = name in this.headers ? `${this.headers[name]}, ${value}` : value;
      this.bytes = new Uint8Array(data);
      Object.freeze(this.headers);
      Object.freeze(this);
    }
    text() { return native.textOf(this.bytes.buffer); }
    json() { return JSON.parse(this.text()); }
  }

  // What the three kinds of connections have in common. on(code, text, data) is their own part.
  class Connection {
    #inbox = [];
    constructor(id, on) {
      this.state = "opening";
      this.error = null;
      waiting.set(id, (kind, code, text, data) => {
        if (kind === NEWS) {
          if (code === "open") this.state = "open";
          on(code, text, data, this.#inbox);
          return;
        }
        waiting.delete(id);
        this.state = "closed";
        if (kind === FAILED) this.error = Object.freeze({ code, message: text });
        on(kind === FAILED ? "failed" : "closed", text, data, this.#inbox);
      });
    }
    receive() { return this.#inbox.splice(0); }
  }
  const check = (connection, what) => {
    if (connection.state === "opening") throw new Error(`${what}: it is not open yet; wait until its state is "open"`);
    return connection.state === "open";  // What is sent to somebody who has left goes nowhere.
  };
  const post = (id, peer, data, { reliable = true, channel = 0 } = {}) => native.net("send", id, peer, data, reliable, channel);

  class Socket extends Connection {
    #id;
    constructor(url, opts = {}) {
      const id = native.net("socket", url, opts);
      super(id, (code, text, data, inbox) => {
        if (code === "text" || code === "bytes") inbox.push(content(code, data));
        else if (code === "closed") this.closed = Object.freeze({ code: Number.parseInt(text, 10), reason: text.slice(text.indexOf(" ") + 1) });
      });
      this.#id = id;
      this.url = url;
      this.closed = null;
    }
    send(data) { if (check(this, "Socket.send")) post(this.#id, ALL, data); }
    close(code = 1000, reason = "") {
      if (this.state === "closed") return;
      if (this.state === "opening") return void native.cancelled(this.#id);
      native.net("close", this.#id, ALL, code, reason);
    }
  }

  class Link extends Connection {
    #id;
    constructor(address, opts = {}) {
      const id = native.net("link", address, opts);
      super(id, (code, text, data, inbox) => {
        if (code === "text" || code === "bytes") inbox.push(content(code, data));
        else if (code === "ping") this.ping = Number(text.slice(text.indexOf(" "))) / 1000;
      });
      this.#id = id;
      this.address = address;
      this.ping = 0;
    }
    send(data, opts) { if (check(this, "Link.send")) post(this.#id, ALL, data, opts); }
    close() {
      if (this.state === "closed") return;
      if (this.state === "opening") return void native.cancelled(this.#id);
      native.net("close", this.#id, ALL, 0, "");
    }
  }

  class Peer {
    #host;
    constructor(host, id, address) {
      this.#host = host;
      this.id = id;
      this.address = address;
      this.connected = true;
      this.ping = 0;
    }
    send(data, opts) { if (this.connected) post(this.#host, this.id, data, opts); }
    close() { if (this.connected) native.net("close", this.#host, this.id, 0, ""); }
  }
  class Host extends Connection {
    #id; #peers = new Map();
    constructor(opts = {}) {
      const id = native.net("host", "", opts);
      super(id, (code, text, data, inbox) => {
        const space = text.indexOf(" "), first = Number(space < 0 ? text : text.slice(0, space)), rest = text.slice(space + 1);
        const peer = this.#peers.get(first);
        if (code === "open") {
          this.port = first;
          this.addresses = Object.freeze(space < 0 || !rest ? [] : rest.split(" "));
        } else if (code === "joined") {
          const joined = new Peer(id, first, rest);
          this.#peers.set(first, joined);
          inbox.push({ type: "joined", peer: joined });
        } else if (code === "left") {
          peer.connected = false;
          this.#peers.delete(first);
          inbox.push({ type: "left", peer, reason: rest });
        } else if (code === "ping") peer.ping = Number(rest) / 1000;
        else if (code === "text" || code === "bytes") inbox.push({ type: "message", peer, data: content(code, data) });
        else {
          for (const each of this.#peers.values()) each.connected = false;
          this.#peers.clear();
        }
      });
      this.#id = id;
      this.port = 0;
      this.addresses = Object.freeze([]);
    }
    get peers() { return [...this.#peers.values()]; }
    send(data, opts) { if (check(this, "Host.send")) post(this.#id, ALL, data, opts); }
    close() { if (this.state !== "closed") native.net("close", this.#id, ALL, 0, ""); }
  }

  // Closing what never opened has no other side to wait for.
  native.cancelled = (id) => {
    native.cancel(id);
    waiting.get(id)?.(0, "", "1000 ");
  };

  native.context({ net: Object.freeze({
    fetch: (url, opts = {}) => new Pending(native.net("fetch", url, opts), (about, data) => new HttpResponse(about, data)),
    socket: (url, opts) => new Socket(url, opts),
    host: (opts) => new Host(opts),
    join: (address, opts) => new Link(address, opts),
  }) });
}
