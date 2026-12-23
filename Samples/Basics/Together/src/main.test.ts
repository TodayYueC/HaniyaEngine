import { defineTest } from "@haniya/engine";
import { Room } from "./room.js";

// Two rooms in one game talk to each other over the network of this computer.
defineTest("both sides agree, also about who was first and who comes back", function* (t) {
  const host = Room.open(t.ctx.net, true, 3, 0);
  while (!host.status.startsWith("Hosting")) { host.update(t.ctx.dt, [1, 1]); yield 1; }
  const port = host.status.split(":").at(-1)!, guest = Room.join(t.ctx.net, `127.0.0.1:${port}`);
  const both = function* (steps: number, x = 0) { for (let i = 0; i < steps; i++) { host.update(t.ctx.dt, [1, 1]); guest.update(t.ctx.dt, [x + i * 0.05, 2]); yield 1; } };
  const same = () => {
    t.equal(guest.apples, host.apples);
    t.equal([...guest.players.values()].map((p) => [p.id, p.apples]).sort(), [...host.players.values()].map((p) => [p.id, p.apples]).sort());
  };
  while (!guest.me && !guest.over) yield* both(1);
  yield* both(20);
  t.equal([host.me, guest.me], [1, 2]);
  same();
  guest.take(0); host.take(0); guest.take(3);  // The host is faster for the first.
  yield* both(20, 2);
  same();
  t.equal([host.players.get(1)!.apples, host.players.get(2)!.apples], [1, 1]);
  t.near(host.placeOf(host.players.get(2)!)[0], 2 + 19 * 0.05 - 0.15 / t.ctx.dt * 0.05, 0.25, "shown a moment in the past");
  guest.close();
  yield* both(20);
  t.equal(host.players.get(2)!.here, false);
  t.ok(guest.over, guest.status);
});
