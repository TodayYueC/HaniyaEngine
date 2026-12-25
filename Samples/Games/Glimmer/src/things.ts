// What moves without a will: crates, plates and doors, lifts, sparks, and bits of light that fly about.
import { defineSystem, Transform, type StepContext } from "@haniya/engine";
import { Camera2D, Light2D, Sprite, TileMap } from "@haniya/2d-kit";
import { Body } from "@haniya/physics-box2d";
import { game } from "./state";
import { hero, light } from "./hero";
import { play } from "./sounds";
import { all, burst, cell, near, remove, world } from "./world";

const SPARK = 1.5;  // Seconds that a spark burns.

defineSystem({
  name: "glimmer.things", phase: "PreGame", after: ["glimmer.hero"], reads: [Transform], writes: [Body, Sprite, Light2D, Camera2D, TileMap],
  run(ctx: StepContext) {
    if (!world?.ready || !hero) return;
    const dt = game.running ? ctx.dt : 0;
    for (const b of world.beings) {
      if (b.gone || b.e === hero.e) continue;
      b.since += dt;
      if (b.kind === "bit") {
        b.vy -= 12 * dt; b.x += b.vx * dt; b.y += b.vy * dt; b.health -= dt;
        if (b.health <= 0) remove(ctx, b);
        else ctx.setTransform(b.e, { position: [b.x, b.y, 3] });
      }
      if (b.since <= dt || !dt) continue;  // It is there from the next step on.
      if (b.kind === "crate" || b.kind === "spark" || b.kind === "platform") [b.x, b.y] = ctx.get(b.e, Transform)!.position;
      switch (b.kind) {
        case "crate":
          if (b.y < -1 || cell(b.x, b.y - 0.3)?.kind === "hurts") {  // Lost: it comes again where it was.
            burst(ctx, b.x, b.y, [0.7, 0.45, 0.25]);
            ctx.setTransform(b.e, { position: [b.home.x, b.home.y + 0.5, 1] });
            ctx.set(b.e, Body, { velocity: [0, 0] });
          } else if (!b.on && all("plate").some((p) => near(b, p, 0.08, 0.6))) {  // It has found its place and stays there, so that nobody pushes it against the door.
            b.on = true;
            ctx.set(b.e, Body, { kind: "kinematic", velocity: [0, 0] });
          }
          break;
        case "platform": {
          const [tx, ty] = b.home.to!, part = 0.5 - 0.5 * Math.cos((world.seconds / b.home.seconds!) * Math.PI);
          b.vx = (b.home.x + (tx - b.home.x) * part - b.x) / dt; b.vy = (b.home.y + (ty - b.home.y) * part - b.y) / dt;
          ctx.set(b.e, Body, { velocity: [b.vx, b.vy] });
          break;
        }
        case "plate": {
          const down = [hero, ...all("crate")].some((o) => Math.abs(o.x - b.x) < 0.85 && o.y - b.y > 0 && o.y - b.y < 0.75);
          if (down !== b.on) { b.on = down; ctx.set(b.e, Sprite, { image: down ? "plate-down" : "plate-up" }); play(ctx, "door", 0.6); }
          break;
        }
        case "door": {
          const open = b.state === "boss" ? !world.beings.some((o) => o.kind === "boss" && !o.gone && o.state !== "asleep") : all("plate").some((p) => p.on && Math.abs(p.x - b.x) < 14);
          if (open !== b.on) { b.on = open; play(ctx, "door"); }
          const at = ctx.get(b.e, Transform)!.position[1], goal = b.home.y + (open ? b.home.high! : 0);
          ctx.set(b.e, Body, { velocity: [0, Math.max(-4, Math.min(5, (goal - at) / dt))] });
          break;
        }
        case "gate": {
          const open = all("lantern").every((l) => l.on) && !all("lantern").every((l) => l.x > 1000);
          if (open && !b.on) { b.on = true; ctx.set(b.e, Sprite, { image: "gate-open", glow: 1 }); ctx.set(b.e, Light2D, { on: true }); play(ctx, "gate"); game.say("open"); }
          if (b.on && near(hero, b, 0.7, 1.4) && hero.ground !== null && game.stage === "playing") game.go("through");
          break;
        }
        case "spark":
          ctx.set(b.e, Light2D, { intensity: 1.1 * Math.min(1, (SPARK - b.since) * 2) });
          for (const l of all("lantern")) if (near(b, l, 0.6, 1.1)) light(ctx, l);
          if (b.since > SPARK) { burst(ctx, b.x, b.y, [1, 0.8, 0.4], 4, 2); remove(ctx, b); }
          break;
        case "lantern": ctx.set(b.e, Light2D, { radius: b.on ? 9 * Math.min(1, 0.3 + b.since * 2) * (1 + 0.02 * Math.sin(world.seconds * 7 + b.x)) : 1 }); break;
        case "crystal": ctx.setTransform(b.e, { position: [b.x, b.y + 0.12 * Math.sin(world.seconds * 2.5 + b.x), 1] }); break;
      }
    }
    world.beings = world.beings.filter((b) => !b.gone);
    world.seconds += dt;
    world.shake *= 0.86;
  },
});
