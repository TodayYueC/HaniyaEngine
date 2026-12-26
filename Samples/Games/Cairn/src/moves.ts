// How everybody moves. Poses are degrees around x (forward), y (to the left) and z; "hips" is how far the hips go, in legs.
import { Quat, type ClipDesc, type JointDesc } from "@haniya/engine";
import { clipFrom, type JointPose } from "@haniya/animation-gltf";

type Turn = readonly [number, number, number];
type Pose = Readonly<Record<string, Turn>>;
const TAU = Math.PI * 2;

// At rest the weapon points ahead of a hanging arm; a hand turned by 90 makes it longer than the arm.
const STAND: Pose = {
  hips: [0, -0.03, 0], Spine: [3, 0, 0], Chest: [2, -8, 0], Head: [-3, 8, 0],
  "UpperArm.L": [6, 0, 14], "LowerArm.L": [-24, 0, 0], "UpperArm.R": [2, 0, -16], "LowerArm.R": [-30, 0, 0], "Hand.R": [34, 0, 0],
  "UpperLeg.L": [-10, 6, 3], "LowerLeg.L": [12, 0, 0], "Foot.L": [-3, 0, 0], "UpperLeg.R": [6, -12, -4], "LowerLeg.R": [10, 0, 0], "Foot.R": [-8, 0, 0],
};
/** Wide and low, the left foot ahead. */
const GUARD: Pose = { ...STAND, hips: [0, -0.1, 0], "UpperLeg.L": [-34, 8, 6], "LowerLeg.L": [38, 0, 0], "Foot.L": [-4, 0, 0], "UpperLeg.R": [22, -22, -8], "LowerLeg.R": [26, 0, 0], "Foot.R": [-22, 0, 0] };
const LUNGE: Pose = { ...STAND, hips: [0, -0.16, 0.12], "UpperLeg.L": [-52, 6, 5], "LowerLeg.L": [50, 0, 0], "Foot.L": [2, 0, 0], "UpperLeg.R": [36, -16, -6], "LowerLeg.R": [22, 0, 0], "Foot.R": [-30, 0, 0] };

const between = (keys: readonly (readonly [number, Pose])[], t: number): Pose => {
  let i = 0;
  while (i < keys.length - 2 && t >= keys[i + 1]![0]) i++;
  const [t0, a] = keys[i]!, [t1, b] = keys[Math.min(i + 1, keys.length - 1)]!, s = t1 > t0 ? Math.min(1, Math.max(0, (t - t0) / (t1 - t0))) : 1, k = s * s * (3 - 2 * s);
  const out: Record<string, Turn> = {};
  for (const name of new Set([...Object.keys(a), ...Object.keys(b)])) { const p = a[name] ?? [0, 0, 0], q = b[name] ?? [0, 0, 0]; out[name] = [p[0] + (q[0] - p[0]) * k, p[1] + (q[1] - p[1]) * k, p[2] + (q[2] - p[2]) * k]; }
  return out;
};

const walking = (stride: number, knee: number, lean: number, arms: number, bounce: number, armed: Pose) => (t: number): Pose => {
  const s = Math.sin(t * TAU), c = Math.cos(t * TAU), leg = (p: number) => { const a = Math.sin(p), lift = Math.max(0, Math.cos(p)); return { hip: -stride * a - knee * 0.35 * lift, knee: 8 + knee * lift, foot: -10 * a - 4 }; };
  const l = leg(t * TAU), r = leg(t * TAU + Math.PI);
  return {
    hips: [0, -0.05 + bounce * Math.abs(c), 0], Hips: [0, 5 * s, 2 * c], Spine: [lean, 0, 0], Chest: [lean * 0.6, -9 * s, 0], Head: [-lean * 1.2, 5 * s, 0],
    "UpperLeg.L": [l.hip, 0, 2], "LowerLeg.L": [l.knee, 0, 0], "Foot.L": [l.foot, 0, 0], "UpperLeg.R": [r.hip, 0, -2], "LowerLeg.R": [r.knee, 0, 0], "Foot.R": [r.foot, 0, 0],
    "UpperArm.L": [arms * s + 4, 0, 12], "LowerArm.L": [-28 - arms * 0.5 * Math.max(0, -s), 0, 0], "UpperArm.R": [-arms * 0.7 * s + 6, 0, -16], "LowerArm.R": [-34, 0, 0], "Hand.R": [40, 0, 0], ...armed,
  };
};

interface Move { seconds: number; loop?: boolean; pose: ((t: number) => Pose) | readonly (readonly [number, Pose])[] }
const down = (x: number, y = 0, z = 0): Turn => [x, y, z];
const moves: Record<string, Move> = {
  Stand: { seconds: 3, loop: true, pose: (t) => { const s = Math.sin(t * TAU); return { ...STAND, hips: [0, -0.03 + 0.006 * s, 0], Chest: [2 + 1.6 * s, -8, 0], Head: [-3 - s, 8, 0], "UpperArm.L": [6 + s, 0, 14 + s], "UpperArm.R": [2 - s, 0, -16 - s] }; } },
  Walk: { seconds: 1, loop: true, pose: (t) => walking(26, 38, 4, 20, 0.02, {})(t) },
  Run: { seconds: 0.64, loop: true, pose: (t) => walking(46, 84, 15, 48, 0.05, { "UpperArm.R": [34, 0, -26], "LowerArm.R": [-22, 0, 0], "Hand.R": [8, 0, 0] })(t) },
  Fall: { seconds: 0.8, loop: true, pose: (t) => ({ ...STAND, "UpperArm.L": [-20, 0, 58 + 6 * Math.sin(t * TAU)], "UpperArm.R": [-20, 0, -58 - 6 * Math.sin(t * TAU)], "UpperLeg.L": [-38, 0, 4], "LowerLeg.L": [52, 0, 0], "UpperLeg.R": [4, 0, -4], "LowerLeg.R": [34, 0, 0] }) },
  // Three cuts that follow from each other: from the right, back from the left, and from above.
  Cut1: { seconds: 0.62, pose: [
    [0, STAND], [0.26, { ...GUARD, Chest: [6, -48, 0], Spine: [4, -18, 0], Head: [0, 52, 0], "UpperArm.R": [0, -42, -84], "LowerArm.R": [-40, 0, 0], "Hand.R": [40, 0, 0], "UpperArm.L": [-30, 0, 24] }],
    [0.44, { ...LUNGE, Chest: [12, 34, 0], Spine: [8, 16, 0], Head: [-6, -36, 0], "UpperArm.R": [0, 96, -78], "LowerArm.R": [-8, 0, 0], "Hand.R": [84, 0, 0], "UpperArm.L": [30, 0, 40] }],
    [0.6, { ...LUNGE, Chest: [12, 44, 0], Spine: [8, 20, 0], Head: [-6, -40, 0], "UpperArm.R": [0, 118, -66], "LowerArm.R": [-24, 0, 0], "Hand.R": [80, 0, 0], "UpperArm.L": [30, 0, 36] }], [1, STAND]] },
  Cut2: { seconds: 0.58, pose: [
    [0, { ...LUNGE, Chest: [12, 44, 0], Spine: [8, 20, 0], "UpperArm.R": [0, 118, -66], "LowerArm.R": [-24, 0, 0], "Hand.R": [80, 0, 0] }], [0.2, { ...GUARD, Chest: [8, 50, 0], Spine: [6, 22, 0], Head: [0, -52, 0], "UpperArm.R": [0, 128, -84], "LowerArm.R": [-52, 0, 0], "Hand.R": [40, 0, 0] }],
    [0.42, { ...LUNGE, Chest: [10, -34, 0], Spine: [8, -14, 0], Head: [-6, 34, 0], "UpperArm.R": [0, 8, -88], "LowerArm.R": [-6, 0, 0], "Hand.R": [86, 0, 0], "UpperArm.L": [-24, 0, 30] }],
    [0.6, { ...LUNGE, Chest: [10, -46, 0], Spine: [8, -18, 0], Head: [-6, 42, 0], "UpperArm.R": [0, -26, -80], "LowerArm.R": [-10, 0, 0], "Hand.R": [70, 0, 0], "UpperArm.L": [-24, 0, 30] }], [1, STAND]] },
  Cut3: { seconds: 0.8, pose: [
    [0, { ...GUARD, Chest: [4, -40, 0], "UpperArm.R": [0, -26, -80] }], [0.32, { ...GUARD, hips: [0, 0.03, 0], Spine: [-12, 0, 0], Chest: [-14, -10, 0], Head: [14, 0, 0], "UpperArm.R": [-196, 0, -8], "LowerArm.R": [-46, 0, 0], "Hand.R": [36, 0, 0], "UpperArm.L": [-176, 0, 10], "LowerArm.L": [-60, 0, 0] }],
    [0.5, { ...LUNGE, hips: [0, -0.24, 0.16], Spine: [22, 0, 0], Chest: [20, 0, 0], Head: [-26, 0, 0], "UpperArm.R": [-66, 0, 6], "LowerArm.R": [-6, 0, 0], "Hand.R": [54, 0, 0], "UpperArm.L": [-62, 0, -14], "LowerArm.L": [-14, 0, 0] }],
    [0.68, { ...LUNGE, hips: [0, -0.26, 0.16], Spine: [24, 0, 0], Chest: [22, 0, 0], Head: [-28, 0, 0], "UpperArm.R": [-58, 0, 6], "LowerArm.R": [-6, 0, 0], "Hand.R": [54, 0, 0], "UpperArm.L": [-54, 0, -14], "LowerArm.L": [-14, 0, 0] }], [1, STAND]] },
  Heavy: { seconds: 1.15, pose: [
    [0, STAND], [0.34, { ...GUARD, hips: [0, -0.2, -0.1], Hips: [0, -40, 0], Spine: [10, -24, 0], Chest: [8, -40, 0], Head: [-6, 78, 0], "UpperArm.R": [30, -40, -60], "LowerArm.R": [-30, 0, 0], "Hand.R": [70, 0, 0], "UpperArm.L": [-60, -50, 10], "LowerArm.L": [-40, 0, 0] }],
    [0.46, { ...GUARD, hips: [0, -0.22, -0.1], Hips: [0, -46, 0], Spine: [12, -26, 0], Chest: [8, -44, 0], Head: [-6, 84, 0], "UpperArm.R": [34, -46, -62], "LowerArm.R": [-30, 0, 0], "Hand.R": [70, 0, 0], "UpperArm.L": [-60, -50, 10], "LowerArm.L": [-40, 0, 0] }],
    [0.58, { ...LUNGE, hips: [0, -0.18, 0.2], Hips: [0, 200, 0], Spine: [14, 20, 0], Chest: [10, 30, 0], Head: [-6, -10, 0], "UpperArm.R": [0, 60, -86], "LowerArm.R": [-4, 0, 0], "Hand.R": [88, 0, 0], "UpperArm.L": [0, -20, 70] }],
    [0.68, { ...LUNGE, hips: [0, -0.24, 0.24], Hips: [0, 360, 0], Spine: [16, 24, 0], Chest: [12, 38, 0], Head: [-6, -44, 0], "UpperArm.R": [0, 112, -76], "LowerArm.R": [-10, 0, 0], "Hand.R": [86, 0, 0], "UpperArm.L": [20, 0, 50] }], [1, { ...STAND, Hips: [0, 360, 0] }]] },
  Roll: { seconds: 0.62, pose: (t) => {
    const k = Math.min(1, t / 0.82), tuck = Math.sin(Math.min(1, k * 1.15) * Math.PI), spin = 360 * k * k * (3 - 2 * k);
    return { hips: [0, -0.05 - 0.5 * tuck, 0], Hips: down(spin), Spine: down(34 * tuck), Chest: down(30 * tuck), Head: down(36 * tuck), "UpperLeg.L": down(-10 - 100 * tuck), "LowerLeg.L": down(12 + 112 * tuck), "UpperLeg.R": down(6 - 104 * tuck), "LowerLeg.R": down(10 + 112 * tuck),
      "UpperArm.L": [-60 * tuck, 0, 14 + 20 * tuck], "LowerArm.L": down(-24 - 70 * tuck), "UpperArm.R": [-40 * tuck, 0, -16 - 24 * tuck], "LowerArm.R": down(-30 - 60 * tuck), "Hand.R": down(34) };
  } },
  Hurt: { seconds: 0.42, pose: [[0, STAND], [0.28, { ...GUARD, hips: [0, -0.08, -0.12], Spine: [-16, 14, 0], Chest: [-14, 16, 6], Head: [-14, 0, 8], "UpperArm.L": [-26, 0, 46], "UpperArm.R": [-10, 0, -50] }], [1, STAND]] },
  Die: { seconds: 1.5, pose: [[0, STAND], [0.18, { ...GUARD, hips: [0, -0.1, -0.1], Spine: [-16, 0, 0], Chest: [-18, 0, 0], Head: [-20, 0, 0], "UpperArm.L": [-30, 0, 50], "UpperArm.R": [-20, 0, -50] }],
    [0.45, { hips: [0, -0.5, 0], Spine: [16, 0, 0], Chest: [14, 0, 0], Head: [26, 0, 0], "UpperLeg.L": [-14, 0, 8], "LowerLeg.L": [104, 0, 0], "UpperLeg.R": [-6, 0, -8], "LowerLeg.R": [98, 0, 0], "Foot.L": [40, 0, 0], "Foot.R": [40, 0, 0], "UpperArm.L": [10, 0, 14], "UpperArm.R": [10, 0, -14] }],
    [0.62, { hips: [0, -0.52, 0], Spine: [18, 0, 0], Chest: [16, 0, 0], Head: [30, 0, 0], "UpperLeg.L": [-14, 0, 8], "LowerLeg.L": [104, 0, 0], "UpperLeg.R": [-6, 0, -8], "LowerLeg.R": [98, 0, 0], "Foot.L": [40, 0, 0], "Foot.R": [40, 0, 0], "UpperArm.L": [10, 0, 14], "UpperArm.R": [10, 0, -14] }],
    [0.86, { hips: [0, -0.86, 0.42], Hips: [82, 0, 0], Spine: [4, 0, 4], Chest: [0, 0, 6], Head: [-10, 50, 0], "UpperLeg.L": [-6, 0, 8], "LowerLeg.L": [20, 0, 0], "UpperLeg.R": [4, 0, -10], "LowerLeg.R": [30, 0, 0], "Foot.L": [50, 0, 0], "Foot.R": [50, 0, 0], "UpperArm.L": [-120, 0, 40], "LowerArm.L": [-40, 0, 0], "UpperArm.R": [-40, 0, -50] }],
    [1, { hips: [0, -0.87, 0.42], Hips: [84, 0, 0], Spine: [3, 0, 4], Chest: [0, 0, 6], Head: [-10, 54, 0], "UpperLeg.L": [-6, 0, 8], "LowerLeg.L": [14, 0, 0], "UpperLeg.R": [4, 0, -10], "LowerLeg.R": [24, 0, 0], "Foot.L": [50, 0, 0], "Foot.R": [50, 0, 0], "UpperArm.L": [-120, 0, 44], "LowerArm.L": [-40, 0, 0], "UpperArm.R": [-40, 0, -54] }]] },
  Drink: { seconds: 1.1, pose: [[0, STAND], [0.3, { ...STAND, Head: [-18, 0, 0], "UpperArm.L": [-64, -30, 8], "LowerArm.L": [-118, 0, 0] }], [0.7, { ...STAND, Head: [-26, 0, 0], Chest: [-6, 0, 0], "UpperArm.L": [-72, -30, 8], "LowerArm.L": [-124, 0, 0] }], [1, STAND]] },
  Kneel: { seconds: 3, loop: true, pose: (t) => ({ hips: [0, -0.46, 0], Spine: [12 + Math.sin(t * TAU), 0, 0], Chest: [8, 0, 0], Head: [10, 0, 0], "UpperLeg.L": [-84, 0, 6], "LowerLeg.L": [92, 0, 0], "UpperLeg.R": [2, 0, -6], "LowerLeg.R": [96, 0, 0], "Foot.R": [44, 0, 0], "UpperArm.L": [-34, 0, 10], "LowerArm.L": [-50, 0, 0], "UpperArm.R": [-6, 0, -14], "LowerArm.R": [-20, 0, 0], "Hand.R": [70, 0, 0] }) },
  Touch: { seconds: 1, pose: [[0, STAND], [0.4, { ...LUNGE, hips: [0, -0.08, 0.06], Spine: [8, 0, 0], "UpperArm.L": [-86, -8, 4], "LowerArm.L": [-8, 0, 0], "Hand.L": [-60, 0, 0] }], [0.65, { ...LUNGE, hips: [0, -0.08, 0.06], Spine: [10, 0, 0], "UpperArm.L": [-88, -8, 4], "LowerArm.L": [-6, 0, 0], "Hand.L": [-60, 0, 0] }], [1, STAND]] },
  // Of the frozen.
  Shamble: { seconds: 1.5, loop: true, pose: (t) => ({ ...walking(20, 26, 12, 12, 0.015, { "UpperArm.R": [-14, 0, -20], "LowerArm.R": [-36, 0, 0], "Hand.R": [50, 0, 0] })(t), Head: [6, 0, 10 * Math.sin(t * TAU)] }) },
  Swipe: { seconds: 1.15, pose: [[0, STAND], [0.4, { ...GUARD, Chest: [-4, -50, 0], Spine: [0, -20, 0], Head: [0, 56, 0], "UpperArm.R": [-40, -30, -96], "LowerArm.R": [-60, 0, 0], "Hand.R": [20, 0, 0], "UpperArm.L": [-50, 0, 20] }], [0.5, { ...GUARD, Chest: [-4, -54, 0], Spine: [0, -22, 0], Head: [0, 60, 0], "UpperArm.R": [-42, -34, -98], "LowerArm.R": [-62, 0, 0], "Hand.R": [20, 0, 0], "UpperArm.L": [-50, 0, 20] }],
    [0.62, { ...LUNGE, Chest: [20, 40, 0], Spine: [14, 18, 0], Head: [-10, -44, 0], "UpperArm.R": [0, 110, -64], "LowerArm.R": [-6, 0, 0], "Hand.R": [84, 0, 0], "UpperArm.L": [30, 0, 40] }], [0.76, { ...LUNGE, Chest: [20, 46, 0], Spine: [14, 20, 0], Head: [-10, -48, 0], "UpperArm.R": [0, 120, -58], "LowerArm.R": [-10, 0, 0], "Hand.R": [84, 0, 0], "UpperArm.L": [30, 0, 40] }], [1, STAND]] },
  Cast: { seconds: 1.4, pose: [[0, STAND], [0.45, { ...GUARD, Spine: [-10, -10, 0], Chest: [-10, -20, 0], Head: [6, 26, 0], "UpperArm.R": [-150, 0, -20], "LowerArm.R": [-40, 0, 0], "Hand.R": [100, 0, 0], "UpperArm.L": [-90, 0, 20], "LowerArm.L": [-20, 0, 0] }], [0.6, { ...GUARD, Spine: [-12, -12, 0], Chest: [-12, -22, 0], Head: [6, 28, 0], "UpperArm.R": [-156, 0, -20], "LowerArm.R": [-40, 0, 0], "Hand.R": [100, 0, 0], "UpperArm.L": [-94, 0, 20], "LowerArm.L": [-20, 0, 0] }],
    [0.7, { ...LUNGE, Spine: [16, 6, 0], Chest: [14, 14, 0], Head: [-18, -14, 0], "UpperArm.R": [-84, 10, -8], "LowerArm.R": [-10, 0, 0], "Hand.R": [70, 0, 0], "UpperArm.L": [20, 0, 30] }], [1, STAND]] },
  Slam: { seconds: 1.7, pose: [[0, STAND], [0.36, { ...GUARD, hips: [0, 0, -0.05], Spine: [-14, 0, 0], Chest: [-20, 0, 0], Head: [16, 0, 0], "UpperArm.R": [-190, 0, -6], "LowerArm.R": [-50, 0, 0], "Hand.R": [20, 0, 0], "UpperArm.L": [-180, 0, 8], "LowerArm.L": [-64, 0, 0] }], [0.5, { ...GUARD, hips: [0, 0.02, -0.06], Spine: [-17, 0, 0], Chest: [-23, 0, 0], Head: [18, 0, 0], "UpperArm.R": [-196, 0, -6], "LowerArm.R": [-54, 0, 0], "Hand.R": [20, 0, 0], "UpperArm.L": [-186, 0, 8], "LowerArm.L": [-66, 0, 0] }],
    [0.58, { ...LUNGE, hips: [0, -0.3, 0.12], Spine: [30, 0, 0], Chest: [26, 0, 0], Head: [-36, 0, 0], "UpperArm.R": [-56, 0, 8], "LowerArm.R": [-4, 0, 0], "Hand.R": [24, 0, 0], "UpperArm.L": [-54, 0, -12], "LowerArm.L": [-10, 0, 0] }], [0.8, { ...LUNGE, hips: [0, -0.32, 0.12], Spine: [32, 0, 0], Chest: [27, 0, 0], Head: [-38, 0, 0], "UpperArm.R": [-54, 0, 8], "LowerArm.R": [-4, 0, 0], "Hand.R": [24, 0, 0], "UpperArm.L": [-52, 0, -12], "LowerArm.L": [-10, 0, 0] }], [1, STAND]] },
  Sweep: { seconds: 1.8, pose: [[0, STAND], [0.4, { ...GUARD, hips: [0, -0.16, 0], Hips: [0, -40, 0], Spine: [10, -26, 0], Chest: [10, -46, 0], Head: [-10, 90, 0], "UpperArm.R": [0, -50, -72], "LowerArm.R": [-20, 0, 0], "Hand.R": [76, 0, 0], "UpperArm.L": [-60, -60, 10], "LowerArm.L": [-40, 0, 0] }], [0.5, { ...GUARD, hips: [0, -0.18, 0], Hips: [0, -46, 0], Spine: [10, -28, 0], Chest: [10, -50, 0], Head: [-10, 96, 0], "UpperArm.R": [0, -56, -72], "LowerArm.R": [-20, 0, 0], "Hand.R": [76, 0, 0], "UpperArm.L": [-60, -60, 10], "LowerArm.L": [-40, 0, 0] }],
    [0.66, { ...LUNGE, hips: [0, -0.22, 0.05], Hips: [0, 40, 0], Spine: [14, 26, 0], Chest: [12, 46, 0], Head: [-10, -84, 0], "UpperArm.R": [0, 112, -66], "LowerArm.R": [-6, 0, 0], "Hand.R": [88, 0, 0], "UpperArm.L": [20, 0, 50] }], [0.8, { ...LUNGE, hips: [0, -0.22, 0.05], Hips: [0, 46, 0], Spine: [14, 28, 0], Chest: [12, 50, 0], Head: [-10, -88, 0], "UpperArm.R": [0, 118, -62], "LowerArm.R": [-10, 0, 0], "Hand.R": [88, 0, 0], "UpperArm.L": [20, 0, 50] }], [1, STAND]] },
  Roar: { seconds: 2.2, pose: (t) => { const k = Math.sin(Math.min(1, t * 1.6) * Math.PI / 2) * Math.min(1, (1 - t) * 4), shake = Math.sin(t * 70) * 1.6 * k; return { ...GUARD, Spine: [-14 * k, 0, shake], Chest: [-22 * k + 2, 0, shake], Head: [-26 * k, 0, shake], "UpperArm.L": [-20 * k, 0, 14 + 62 * k], "LowerArm.L": [-24 - 40 * k, 0, 0], "UpperArm.R": [-20 * k, 0, -16 - 62 * k], "LowerArm.R": [-30 - 30 * k, 0, 0], "Hand.R": [34, 0, 0] }; } },
  Sleep: { seconds: 4, loop: true, pose: (t) => ({ hips: [0, -0.5, 0], Spine: [26 + Math.sin(t * TAU), 0, 0], Chest: [22, 0, 0], Head: [34, 0, 0], "UpperLeg.L": [-86, 8, 6], "LowerLeg.L": [96, 0, 0], "UpperLeg.R": [0, 0, -6], "LowerLeg.R": [98, 0, 0], "Foot.R": [44, 0, 0], "UpperArm.L": [-40, 0, 6], "LowerArm.L": [-46, 0, 0], "UpperArm.R": [-34, 0, -10], "LowerArm.R": [-30, 0, 0], "Hand.R": [60, 0, 0] }) },
};
export type MoveName = "Stand" | "Walk" | "Run" | "Fall" | "Cut1" | "Cut2" | "Cut3" | "Heavy" | "Roll" | "Hurt" | "Die" | "Drink" | "Kneel" | "Touch" | "Shamble" | "Swipe" | "Cast" | "Slam" | "Sweep" | "Roar" | "Sleep";
export const secondsOf = (name: MoveName): number => moves[name]!.seconds;

/** The moves for a body of any size. */
export function clipsFor(joints: readonly JointDesc[]): ClipDesc[] {
  const leg = joints[0]!.position![1]!, rad = Math.PI / 180;
  return Object.entries(moves).map(([name, m]) => clipFrom(name, m.seconds, joints, (time) => {
    const t = m.loop && time >= m.seconds ? 0 : time / m.seconds, pose = typeof m.pose === "function" ? m.pose(t) : between(m.pose, t), out: Record<string, JointPose> = {};
    for (const j of joints) if (pose[j.name] ?? j.name === "Hips") {
      const turn = pose[j.name] ?? [0, 0, 0];
      out[j.name] = { turn: Quat.fromEuler(turn[0] * rad, turn[1] * rad, turn[2] * rad) };
    }
    const h = pose["hips"] ?? [0, 0, 0];
    out["Hips"] = { ...out["Hips"], position: [h[0] * leg, leg + h[1] * leg, h[2] * leg] };
    return out;
  }, { rate: 30 }));
}
