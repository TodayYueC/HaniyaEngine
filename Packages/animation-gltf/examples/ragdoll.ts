/** A character that falls by the laws of physics: copy this file into src/. It needs @haniya/physics-jolt as well.
 *
 *    const doll = fall(ctx, hero, human, [0, 0, 3]);   // Lets go of the clips and flies on with this velocity; pushes go to doll.Chest and the others.
 *    if (rise(ctx, hero)) ...                          // In every step from when it gets up: back to what plays. True once the bodies are gone.
 */
import { Quat, Transform, Vec3, type EntityId, type StepContext, type Vec3 as Point } from "@haniya/engine";
import { Drives, anim } from "@haniya/animation-gltf";
import { Body, Collider, Joint } from "@haniya/physics-jolt";

export interface Part {
  joint: string;
  /** Where the bone ends: a joint, or a way from it as the joint sees it. */
  to: string | readonly [number, number, number];
  radius: number;
  mass: number;
  /** An earlier part that it hangs on. */
  on?: string;
  /** How far it swings to the sides and twists, in radians. */
  swing?: number;
  twist?: number;
}

/** For the names of tests/walker.glb; others need their own list. */
export const human: readonly Part[] = [
  { joint: "Hips", to: "Chest", radius: 0.13, mass: 25 },
  { joint: "Chest", to: "Head", radius: 0.13, mass: 20, on: "Hips", swing: 0.4, twist: 0.3 },
  { joint: "Head", to: [0, 0.12, 0], radius: 0.1, mass: 5, on: "Chest", swing: 0.6, twist: 0.6 },
  ...[".L", ".R"].flatMap((s): Part[] => [
    { joint: `UpperArm${s}`, to: `LowerArm${s}`, radius: 0.05, mass: 2.5, on: "Chest", swing: 1.3, twist: 0.5 },
    { joint: `LowerArm${s}`, to: `Hand${s}`, radius: 0.045, mass: 2, on: `UpperArm${s}`, swing: 1, twist: 0.2 },
    { joint: `UpperLeg${s}`, to: `LowerLeg${s}`, radius: 0.08, mass: 9, on: "Hips", swing: 0.9, twist: 0.3 },
    { joint: `LowerLeg${s}`, to: `Foot${s}`, radius: 0.06, mass: 5, on: `UpperLeg${s}`, swing: 0.8, twist: 0.1 },
  ]),
];

export type Doll = Record<string, EntityId>;

/** The bodies begin where the joints are. A system that calls it writes Transform, Body, Collider, Joint and Drives. */
export function fall(ctx: StepContext, hero: EntityId, parts: readonly Part[] = human, velocity: Point = [0, 0, 0]): Doll {
  const doll: Doll = {}, places: Record<string, { position: Point; rotation: Quat }> = {};
  for (const { joint, to, radius, mass, on, swing = 0.5, twist = 0.2 } of parts) {
    const place = anim.joint(ctx, hero, joint), inside = (at: Point): Point => Quat.rotate(Quat.invert(place.rotation), Vec3.sub(at, place.position));
    const way = typeof to === "string" ? inside(anim.joint(ctx, hero, to).position) : Vec3.scale(to, 1), long = Vec3.length(way);
    const body = ctx.spawn();
    places[joint] = place, doll[joint] = body;
    ctx.add(body, Transform, { position: place.position, rotation: place.rotation });
    ctx.add(body, Collider, { shape: "capsule", size: [radius * 2, Math.max(long, radius * 2.02), radius * 2], center: Vec3.scale(way, 0.5), turn: Quat.fromTo([0, 1, 0], way) });
    ctx.add(body, Body, { mass, velocity, spinDamping: 0.3 });
    ctx.add(body, Drives, { of: hero, joint });
    if (on) ctx.add(body, Joint, { kind: "swingTwist", to: doll[on]!, axis: Vec3.normalize(way), swing: [swing, swing], min: -twist, max: twist });
  }
  return doll;
}

/** The bodies that a hero has fallen apart into; none while it stands. */
export function dollOf(ctx: StepContext, hero: EntityId): EntityId[] {
  const bodies: EntityId[] = [];
  ctx.query([Drives], ({ entities, Drives: { of } }) => entities.forEach((body, i) => void (of[i] === hero && bodies.push(body as EntityId))));
  return bodies;
}

export function rise(ctx: StepContext, hero: EntityId, seconds = 0.4): boolean {
  let gone = true;
  for (const body of dollOf(ctx, hero)) {
    const weight = ctx.get(body, Drives)!.weight - ctx.dt / Math.max(seconds, ctx.dt);
    if (weight > 0) ctx.set(body, Drives, { weight }), gone = false;
    else ctx.destroy(body);
  }
  return gone;
}
