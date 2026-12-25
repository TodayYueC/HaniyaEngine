import { bool, defineComponent, entity, f32, str } from "@haniya/engine";

/** Gives the entity a pose from what it plays. anim.add adds it together with the Pose that it writes. */
export const Animator = defineComponent("animation.Animator", {
  /** The key of the model whose skeleton and shapes these are. */
  model: str(),
  /** Keys of further models whose clips it can play, one in each line. Clips of another skeleton are brought onto this one. */
  sources: str(),
  /** "their joint=joint of this model" in each line, where names alone do not say it. */
  names: str(),
  /** The joint whose way over the ground is the way of the character: anim.motion tells it, and the clips play on the spot. */
  motion: str(),
  /** Its turns around the upright axis as well. */
  turns: bool(),
  /** The clip that plays from the start. */
  start: str(),
  /** Of all clips; 0 holds still. */
  speed: f32(1),
});

/** A joint of an animated entity follows this one, a body of a ragdoll for example, and what hangs on the joint follows it. */
export const Drives = defineComponent("animation.Drives", {
  /** The entity with the Animator. */
  of: entity(),
  joint: str(),
  /** From 0, where the clips have their way, to 1. */
  weight: f32(1),
});
