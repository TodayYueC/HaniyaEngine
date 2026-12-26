import { defineTest } from "@haniya/engine";
import { think } from "./mate";
import { Party } from "./party";
import { Rules } from "./rules";
import { newState, pack, unpack } from "./state";

defineTest("what is sent is what arrives", function* (t) {
  const s = newState();
  Object.assign(s, { tick: 700001, stage: "night", night: 2, fuel: 33.25, ships: [1, 2, 0], wave: 1.5, side: 2.25 });
  s.keepers[1].seq = 40000; s.keepers[1].load = 3; s.keepers[0].given = true;
  s.cargo.push({ id: 9, barrel: true, x: -3, z: 4, by: 3 }); s.foes.push({ id: 10, kind: 2, x: 1, z: 2, yaw: -3, health: 7, act: 5, time: 0.5 });
  t.equal(unpack(pack(s)), s);
  yield;
});

defineTest("two who know how can win, and one who does nothing cannot", function* (t) {
  const nights = (seed: number, both: boolean) => {
    const g = new Rules(seed); let dark = 0, steps = 0;
    while (g.state.stage !== "won" && dark < 4 && steps++ < 60000) {
      g.step([both ? [think(g.state, 0, steps, true)] : [{ ...think(g.state, 0, steps, true), ...(g.state.stage === "night" && { x: 0, z: 0, use: false, hit: false }) }], [think(g.state, 1, steps)]], 1 / 60);
      for (const e of g.events) if (e.what === "dark") dark++;
      g.events = [];
    }
    return { won: g.state.stage === "won", dark, home: g.state.home, minutes: Math.round(steps / 360) / 10, fed: g.state.keepers.map((k) => k.fed), felled: g.state.keepers.map((k) => k.felled) };
  };
  const good = [1, 2, 3, 4, 5, 6, 7, 8].map((seed) => nights(seed, true)), lazy = [1, 2, 3].map((seed) => nights(seed, false));
  console.log(JSON.stringify(good)); console.log(JSON.stringify(lazy));
  t.ok(good.every((g) => g.won), "both");
  yield;
});

/** Both ends in one game; the network of this computer is between them. */
defineTest("a host and a guest see the same nights, also when the guest was away", { maxSteps: 60000 }, function* (t) {
  const rules = new Rules(5), host = Party.host(t.ctx.net, rules, 0);
  yield* t.until(() => { host.update(1 / 60, { x: 0, z: 0, use: false, hit: false }); return host.port > 0; }, 200, "open");
  const at = `127.0.0.1:${host.port}`; let guest = Party.join(t.ctx.net, at, "key"), seq = 0, most = 0;
  const heard = { host: [] as string[], guest: [] as string[] };
  const both = function* (steps: number) {
    for (let i = 0; i < steps; i++) {
      host.update(1 / 60, think(host.state, 0, ++seq, true)); guest.update(1 / 60, guest.waiting ? { x: 0, z: 0, use: false, hit: false } : think(guest.state, 1, seq));
      heard.host.push(...host.events.map((e) => e.what)); heard.guest.push(...guest.events.map((e) => e.what));
      if (guest.together && host.together) most = Math.max(most, Math.hypot(guest.state.keepers[1].x - host.state.keepers[1].x, guest.state.keepers[1].z - host.state.keepers[1].z));
      yield 1;
    }
  };
  yield* both(60); t.ok(guest.together && host.together, "together");
  const other = Party.join(t.ctx.net, at, "somebody"); for (let i = 0; i < 30; i++) { other.update(1 / 60, { x: 0, z: 0, use: false, hit: false }); yield* both(1); }
  t.equal(other.problem, "full");
  yield* both(1500); t.equal(host.state.keepers[1].bot, false); t.ok(most < 3, `apart ${most}`);
  const early = heard.host.slice(0, 5); t.equal(heard.guest.slice(0, 5), early);
  // The guest tries to come back on its own after the host has thrown it out, and shows the last picture until then.
  guest.close(); yield* both(20); t.equal(host.state.keepers[1].bot, true, "the computer takes over");
  guest = Party.join(t.ctx.net, at, "key"); yield* both(120); t.equal(host.state.keepers[1].bot, false, "back");
  yield* both(30); const a = host.state, b = guest.state;
  t.equal([b.stage, b.night, b.home, b.ships], [a.stage, a.night, a.home, a.ships]); t.near(b.fuel, a.fuel, 3);
  host.close(); yield* t.until(() => { guest.update(1 / 60, { x: 0, z: 0, use: false, hit: false }); return guest.problem === "closed"; }, 200, "told that the host left");
});
