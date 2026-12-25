/** A state machine for characters: copy this file into src/ and change it as the game needs. What each entity does is in a component, so saves,
 *  replays and multiplayer have it like everything else.
 *
 *    const hero = defineStates<{ speed: number; grounded: boolean }>({
 *      stand: { play: "Idle", next: (c) => !c.grounded ? "fall" : c.speed > 0.1 && "move" },
 *      move: { play: (c) => ({ Walk: Math.max(0, 1 - c.speed / 5), Run: Math.min(1, c.speed / 5) }), next: (c) => !c.grounded ? "fall" : c.speed <= 0.1 && "stand" },
 *      fall: { play: "Fall", fade: 0.1, next: (c) => c.grounded && "land" },
 *      land: { play: "Land", loop: false, next: (_, now) => now.ended && "stand" },
 *    }, "stand");
 *    // In every step, in a system that has State among its writes:
 *    hero.run(ctx, entity, { speed, grounded });
 */
import { defineComponent, f32, str, type EntityId, type StepContext } from "@haniya/engine";
import { anim, type PlayOptions } from "@haniya/animation-gltf";

export const State = defineComponent("game.State", {
  name: str(),
  /** Seconds that it lasts so far. */
  time: f32(),
});

export interface Rule<About> extends Omit<PlayOptions, "restart"> {
  /** A clip, or several in step with their shares. */
  play: string | ((about: About) => Readonly<Record<string, number>>);
  /** Where it goes from here, looked at in every step; nothing stays. `ended` is true once a clip with loop: false is over. */
  next?: (about: About, now: { time: number; ended: boolean }) => string | false | undefined;
  enter?: (ctx: StepContext, entity: EntityId, about: About) => void;
}

export function defineStates<About>(rules: Readonly<Record<string, Rule<About>>>, first: string) {
  const ruleOf = (name: string): Rule<About> => {
    const rule = rules[name];
    if (!rule) throw new RangeError(`there is no state ${name}; there are ${Object.keys(rules).join(", ")}`);
    return rule;
  };
  ruleOf(first);
  return {
    /** Give the entity a State beside its Animator. Returns the state it is in now. */
    run(ctx: StepContext, entity: EntityId, about: About): string {
      const was = ctx.get(entity, State);
      if (!was) throw new RangeError("the entity needs a State component");
      let { name, time } = was;
      const come = (to: string): void => {
        name = to, time = 0;
        ruleOf(to).enter?.(ctx, entity, about);
      };
      if (!name) come(first);
      else {
        const { layer = 0, loop = true, next } = ruleOf(name);
        const ended = !loop && time > 0 && anim.ready(entity) && (anim.state(entity).playing.filter((p) => p.layer === layer).at(-1)?.ended ?? true);
        const to = next?.(about, { time, ended });
        if (to && to !== name) come(to);
      }
      const { play, next: _next, enter: _enter, ...how } = ruleOf(name), options = { ...how, restart: time === 0 };
      if (typeof play === "string") anim.play(entity, play, options);
      else anim.blend(entity, play(about), options);
      ctx.set(entity, State, { name, time: time + ctx.dt });
      return name;
    },
  };
}
