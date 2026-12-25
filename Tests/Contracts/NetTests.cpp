// ctx.net as a game uses it. Tests/Net.py starts the servers and says where they are.
#include "GameUnderTest.hpp"
#include <chrono>
#include <iostream>
#include <thread>

namespace {
using namespace haniya;
using namespace haniya::test;

std::string http, nobody, host, relay, pretends, secure;

std::string withPorts(std::string code) {
    for (const auto& [name, value] : {std::pair<std::string, std::string>{"$HTTP", http}, {"$NOBODY", nobody}, {"$HOST", host}, {"$RELAY", relay}, {"$PRETENDS", pretends}})
        for (std::size_t at; (at = code.find(name)) != code.npos;) code.replace(at, name.size(), value);
    return code;
}

// Steps in real time until the game says so.
std::string play(Game& game, double seconds = 40, int pause = 4) {
    const auto end = std::chrono::steady_clock::now() + std::chrono::duration<double>(seconds);
    while (std::chrono::steady_clock::now() < end) {
        ok(game.session->step());
        if (game.session->host().log().find("FINISHED") != std::string::npos) return game.session->host().log();
        std::this_thread::sleep_for(std::chrono::milliseconds(pause));
    }
    throw std::runtime_error("the game did not finish:\n" + game.session->host().log());
}

// The recording plays the same again without any network.
void replayed(Game& game) {
    const auto recording = ok(game.session->recordFinish());
    const auto report = ok(game.session->verifyReplay(ok(world::decode(world::encode(recording)))));
    check(report.matches() && !report.rebound(), "a replay gives the same");
}

const char* web = R"js(import { defineSystem } from "@haniya/engine";
const seen = new Set(); let asked;
const wrong = (what, f) => { try { f(); console.log("ACCEPTED " + what); } catch (e) { console.log("refused " + what + ": " + e.message); } };
defineSystem({ name: "web", run(ctx) {
  const at = "http://127.0.0.1:$HTTP", { net } = ctx;
  if (!asked) {
    asked = {
      hello: net.fetch(at + "/moved"), missing: net.fetch(at + "/none"), large: net.fetch(at + "/large"),
      post: net.fetch(at + "/echo", { body: JSON.stringify({ name: "Zoë" }), headers: { "X-Mine": "yes", "Content-Type": "application/json" } }),
      bytes: net.fetch(at + "/echo", { method: "PUT", body: new Uint16Array([65, 66, 67]).subarray(1) }),
      head: net.fetch(at + "/none", { method: "DELETE" }),
      nobody: net.fetch("http://127.0.0.1:$NOBODY/"), nowhere: net.fetch("https://nowhere.invalid/"),
      slow: net.fetch(at + "/slow", { timeout: 1 }), insecure: net.fetch("https://127.0.0.1:$PRETENDS/hello"), stopped: net.fetch(at + "/slow"),
    };
    asked.stopped.cancel();
    wrong("scheme", () => net.fetch("file:///c:/x"));
    wrong("line break", () => net.fetch(at + "/ HTTP/1.1\r\nX: y"));
    wrong("header", () => net.fetch(at, { headers: { "X-A": "b\r\nX-C: d" } }));
    wrong("header name", () => net.fetch(at, { headers: { "X A": "b" } }));
    wrong("object", () => net.fetch(at, { body: { a: 1 } }));
    wrong("timeout", () => net.fetch(at, { timeout: -1 }));
    wrong("ws", () => net.socket(at));
    wrong("port", () => net.host({ port: 70000 }));
    wrong("address", () => net.host({ address: 7 }));
    wrong("fetch", () => fetch(at));
  }
  for (const [name, p] of Object.entries(asked)) if (p.state !== "waiting" && !seen.has(name)) {
    seen.add(name);
    const v = p.value;
    console.log(name + " " + (v ? `${v.status} ${v.ok} ${v.bytes.length} ${v.bytes.length < 200 ? v.text() : v.bytes[70001]} ${v.headers["x-two"]} ${v.url.replace(at, "")}` : `${p.error.code}: ${p.error.message}`));
  }
  if (seen.size === Object.keys(asked).length) console.log("FINISHED");
} });
)js";

void testWeb(const fs::path& tmp) {
    Game game(tmp / "web", withPorts(web), tmp / "user", false);
    check(!game.session->recordStart(), "records");
    const auto log = play(game);
    check(log.find("ACCEPTED") == log.npos, log);
    for (const char* part : {"hello 200 true 6 你好 undefined /hello", "missing 404 false 12 nothing here", "large 200 true 5120000 113", "nobody unreachable",
                             "nowhere unreachable", "slow timeout", secure.c_str(), "stopped cancelled", "refused line break: an address has no spaces or line breaks",
                             R"({"method": "POST", "body": "{\"name\":\"Zo)", R"(\"}", "type": "application/json", "mine": "yes"} a /echo)", "{\"method\": \"PUT\", \"body\": \"B\\u0000C\\u0000\"",
                             R"("method": "DELETE", "body": "", "type": null)"})
        expect(log, part);
    replayed(game);
}

const char* sockets = R"js(import { defineSystem } from "@haniya/engine";
const at = "ws://127.0.0.1:$HTTP"; let mine, theirs, broken, refused, nobody, step = 0; const said = new Set();
defineSystem({ name: "sockets", run(ctx) {
  if (!mine) {
    mine = ctx.net.socket(at + "/chat"); theirs = ctx.net.socket(at + "/chat"); broken = ctx.net.socket(at + "/chat");
    refused = ctx.net.socket(at + "/hello"); nobody = ctx.net.socket("ws://127.0.0.1:$NOBODY");
    try { mine.send("early"); console.log("ACCEPTED early"); } catch (e) { console.log(e.message); }
  }
  for (const m of mine.receive()) {
    if (step === 0) {
      console.log("first " + m); step = 1;
    } else if (typeof m === "string") console.log("text " + (m.length > 9 ? m.length : m));
    else console.log("bytes " + m.join());
    if (typeof m === "string" && m.length > 9) mine.close(3001, "done");
  }
  if (step === 1 && [mine, theirs, broken].every((s) => s.state === "open")) {
    step = 2;
    mine.send("grüße"); mine.send(new Uint8Array([1, 0, 255])); mine.send("x".repeat(300000));
    theirs.send("bye"); broken.send("drop");
  }
  for (const [name, s] of Object.entries({ mine, theirs, broken, refused, nobody })) if (s.state === "closed" && !said.has(name)) {
    said.add(name);
    console.log(`${name} closed ${s.closed?.code} ${s.closed?.reason} ${s.error?.code}`);
    s.send("ignored"); s.close();
  }
  if (said.size === 5) console.log("FINISHED");
} });
)js";

void testSockets(const fs::path& tmp) {
    Game game(tmp / "sockets", withPorts(sockets), tmp / "user", false);
    check(!game.session->recordStart(), "records");
    const auto log = play(game);
    check(log.find("ACCEPTED") == log.npos, log);
    for (const char* part : {"it is not open yet", "first welcome", "text grüße", "bytes 1,0,255", "text 300000", "mine closed 3001 done undefined",
                             "theirs closed 4001 够了 undefined", "broken closed undefined undefined lost", "refused closed undefined undefined refused",
                             "nobody closed undefined undefined unreachable"})
        expect(log, part);
    replayed(game);
}

// 300 reliable messages in order and a large one, both ways, over a connection that loses one packet in twenty.
// Of 300 unreliable ones about 240 arrive: some are lost and some overtaken. Nothing else may keep them back, however much the delay varies.
const char* links = R"js(import { defineSystem } from "@haniya/engine";
let host, a, b, full, taken, nobody, own, near, foreign, noAddress, next = 0, back = 0, sent = 0, large = 0, loose = 0, seen = -1, end = 0; const said = new Set();
const say = (s) => { if (!said.has(s)) { said.add(s); console.log(s); } };
defineSystem({ name: "links", run(ctx) {
  const { net } = ctx;
  if (!host) { host = net.host({ port: $HOST, peers: 2, timeout: 2 }); taken = net.host({ port: $HOST }); nobody = net.join("127.0.0.1:$NOBODY", { timeout: 1 });
    own = net.host({ address: "127.0.0.1" }); foreign = net.host({ address: "203.0.113.7" }); noAddress = net.host({ address: "home" }); }
  if (own.state === "open" && !near) near = net.join("127.0.0.1:" + own.port);
  if (own.receive().some(e => e.type === "joined")) { say("joined at an address"); own.close(); }
  if (host.state === "open" && !a) { say("port " + (host.port === $HOST) + " " + Array.isArray(host.addresses)); a = net.join("127.0.0.1:$RELAY"); }
  if (a?.state === "open" && !b) { b = net.join("localhost:$HOST"); a.send(new Uint8Array(400000).fill(7), { channel: 1 }); }
  if (host.peers.length === 2 && !full) full = net.join("127.0.0.1:$HOST");
  if (a?.state === "open" && sent < 300) { a.send(JSON.stringify(sent++)); a.send(new Uint32Array([sent]), { reliable: false }); }
  for (const e of host.receive()) {
    if (e.type === "joined") { say("joined " + e.peer.id + " " + /^(127\.0\.0\.1|\[::1\]):\d+$/.test(e.peer.address)); /* localhost may be either */ }
    else if (e.type === "left") { say("left " + e.peer.id + " " + e.reason + " " + e.peer.connected); e.peer.send("nobody"); }
    else if (typeof e.data === "string") {
      if (Number(e.data) !== next++) console.log("OUT OF ORDER " + e.data);
      e.peer.send(e.data);
      if (next === 300) host.send("all");
    } else if (e.data.length > 4) { large = e.data.length; if (e.data.some((x) => x !== 7)) console.log("BROKEN"); }
    else { const n = new Uint32Array(e.data.buffer)[0]; if (n <= seen) console.log("OLDER"); seen = n; loose++; }
  }
  for (const m of a?.receive() ?? []) if (m === "all") say("a heard all"); else if (Number(m) !== back++) console.log("OUT OF ORDER back " + m);
  for (const m of b?.receive() ?? []) say("b heard " + m);
  for (const [name, c] of Object.entries({ taken, nobody, full, foreign, noAddress })) if (c?.state === "closed") say(name + " " + c.error?.code);
  if (back === 300 && large && said.has("a heard all") && said.has("b heard all") && full?.state === "closed" && nobody.state === "closed") {
    if (!end) { end = 1; say("counted " + loose); say(`large ${large} loose ${loose > 150 && loose < 300} ping ${a.ping > 0.06 && a.ping < 0.4} peers ${host.peers.length}`); a.close(); host.peers[1].close(); }
    if (end === 1 && a.state === "closed" && b.state === "closed" && host.peers.length === 0) { end = 2; say(`a ${a.error} b ${b.error}`); host.close(); }
    if (end === 2 && host.state === "closed") say("FINISHED");
  }
} });
)js";

void testLinks(const fs::path& tmp) {
    Game game(tmp / "links", withPorts(links), tmp / "user", false);
    check(!game.session->recordStart(), "records");
    const auto log = play(game, 40, 16);  // At the pace of a game: messages sent closer together overtake each other more often.
    std::cout << log;
    for (const char* bad : {"OUT OF ORDER", "BROKEN", "OLDER"}) check(log.find(bad) == log.npos, log);
    for (const char* part : {"port true true", "joined 1 true", "joined 2 true", "taken denied", "foreign denied", "noAddress denied", "joined at an address", "nobody unreachable", "full full", "large 400000 loose true ping true peers 2",
                             "left 1 closed false", "a null b null"})
        expect(log, part);
    replayed(game);
}

// One side vanishes without a word, and one is closed by quitting the game right after its last message.
const char* hosting = R"js(import { defineSystem } from "@haniya/engine";
let host; defineSystem({ name: "h", run(ctx) {
  host ??= ctx.net.host({ port: $HOST, timeout: 1 });
  for (const e of host.receive()) { console.log(e.type + " " + (e.data ?? e.reason ?? "")); if (e.type === "left") console.log("FINISHED"); }
} });)js";
const char* joining = R"js(import { defineSystem } from "@haniya/engine";
let link; defineSystem({ name: "j", run(ctx) {
  link ??= ctx.net.join("127.0.0.1:$HOST", { timeout: 1 });
  if (link.state === "open") { link.send("last words"); console.log("FINISHED"); }
  if (link.error) console.log("FINISHED " + link.error.code);
} });)js";

void testQuitting(const fs::path& tmp) {
    Game stays(tmp / "stays", withPorts(hosting), tmp / "user", false);
    stays.log(1);
    {
        Game leaves(tmp / "leaves", withPorts(joining), tmp / "user", false);
        play(leaves);
    }
    const auto log = play(stays);
    expect(log, "message last words");
    expect(log, "left closed");
}
}  // namespace

int main(int argc, char** argv) {
    if (argc != 7) return 2;
    http = argv[1], nobody = argv[2], host = argv[3], relay = argv[4], pretends = argv[5], secure = argv[6];
    const auto tmp = fs::temp_directory_path() / ("haniya-net-" + http);
    int failed = 0;
    for (const auto& [name, run] : {std::pair<const char*, void (*)(const fs::path&)>{"web", testWeb}, {"sockets", testSockets}, {"links", testLinks}, {"quitting", testQuitting}}) {
        try {
            run(tmp);
            std::cout << name << ": ok" << std::endl;
        } catch (const std::exception& e) {
            std::cout << name << " FAILED: " << e.what() << std::endl;
            ++failed;
        }
    }
    std::error_code ec;
    fs::remove_all(tmp, ec);
    return failed;
}
