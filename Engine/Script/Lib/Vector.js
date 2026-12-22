// Vectors are plain arrays, so they go straight into components, uniforms and meshes. Every
// function returns a new array and leaves its arguments alone.
(native, lib) => {
  "use strict";
  const clamp = (v, low, high) => (v < low ? low : v > high ? high : v);

  lib.Scalar = Object.freeze({
    clamp,
    lerp: (a, b, t) => a + (b - a) * t,
    inverseLerp: (a, b, v) => (v - a) / (b - a),
    remap: (v, a, b, c, d) => c + ((v - a) / (b - a)) * (d - c),
    smoothstep: (low, high, v) => {
      const t = clamp((v - low) / (high - low), 0, 1);
      return t * t * (3 - 2 * t);
    },
    damp: (from, to, rate, dt) => to + (from - to) * Math.exp(-rate * dt),
    radians: (degrees) => (degrees * Math.PI) / 180,
    degrees: (radians) => (radians * 180) / Math.PI,
  });

  const unit = (length) => (length > 0 ? 1 / length : 0);

  const Vec2 = {
    of: (x = 0, y = x) => [x, y],
    add: (a, b) => [a[0] + b[0], a[1] + b[1]],
    sub: (a, b) => [a[0] - b[0], a[1] - b[1]],
    mul: (a, b) => [a[0] * b[0], a[1] * b[1]],
    scale: (a, s) => [a[0] * s, a[1] * s],
    addScaled: (a, b, s) => [a[0] + b[0] * s, a[1] + b[1] * s],
    negate: (a) => [-a[0], -a[1]],
    dot: (a, b) => a[0] * b[0] + a[1] * b[1],
    cross: (a, b) => a[0] * b[1] - a[1] * b[0],
    length: (a) => Math.sqrt(a[0] * a[0] + a[1] * a[1]),
    lengthSquared: (a) => a[0] * a[0] + a[1] * a[1],
    distance: (a, b) => Vec2.length(Vec2.sub(a, b)),
    normalize: (a) => Vec2.scale(a, unit(Vec2.length(a))),
    lerp: (a, b, t) => [a[0] + (b[0] - a[0]) * t, a[1] + (b[1] - a[1]) * t],
    min: (a, b) => [Math.min(a[0], b[0]), Math.min(a[1], b[1])],
    max: (a, b) => [Math.max(a[0], b[0]), Math.max(a[1], b[1])],
    equals: (a, b, tolerance = 0) => Math.abs(a[0] - b[0]) <= tolerance && Math.abs(a[1] - b[1]) <= tolerance,
    rotate: (a, angle) => {
      const c = Math.cos(angle), s = Math.sin(angle);
      return [a[0] * c - a[1] * s, a[0] * s + a[1] * c];
    },
    angle: (a) => Math.atan2(a[1], a[0]),
  };

  const Vec3 = {
    of: (x = 0, y = x, z = y) => [x, y, z],
    add: (a, b) => [a[0] + b[0], a[1] + b[1], a[2] + b[2]],
    sub: (a, b) => [a[0] - b[0], a[1] - b[1], a[2] - b[2]],
    mul: (a, b) => [a[0] * b[0], a[1] * b[1], a[2] * b[2]],
    scale: (a, s) => [a[0] * s, a[1] * s, a[2] * s],
    addScaled: (a, b, s) => [a[0] + b[0] * s, a[1] + b[1] * s, a[2] + b[2] * s],
    negate: (a) => [-a[0], -a[1], -a[2]],
    dot: (a, b) => a[0] * b[0] + a[1] * b[1] + a[2] * b[2],
    cross: (a, b) => [a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]],
    length: (a) => Math.sqrt(a[0] * a[0] + a[1] * a[1] + a[2] * a[2]),
    lengthSquared: (a) => a[0] * a[0] + a[1] * a[1] + a[2] * a[2],
    distance: (a, b) => Vec3.length(Vec3.sub(a, b)),
    normalize: (a) => Vec3.scale(a, unit(Vec3.length(a))),
    lerp: (a, b, t) => [a[0] + (b[0] - a[0]) * t, a[1] + (b[1] - a[1]) * t, a[2] + (b[2] - a[2]) * t],
    min: (a, b) => [Math.min(a[0], b[0]), Math.min(a[1], b[1]), Math.min(a[2], b[2])],
    max: (a, b) => [Math.max(a[0], b[0]), Math.max(a[1], b[1]), Math.max(a[2], b[2])],
    equals: (a, b, tolerance = 0) =>
      Math.abs(a[0] - b[0]) <= tolerance && Math.abs(a[1] - b[1]) <= tolerance && Math.abs(a[2] - b[2]) <= tolerance,
    reflect: (a, normal) => Vec3.addScaled(a, normal, -2 * Vec3.dot(a, normal)),
    angle: (a, b) => Math.atan2(Vec3.length(Vec3.cross(a, b)), Vec3.dot(a, b)),
  };

  const Vec4 = {
    of: (x = 0, y = x, z = y, w = z) => [x, y, z, w],
    add: (a, b) => [a[0] + b[0], a[1] + b[1], a[2] + b[2], a[3] + b[3]],
    sub: (a, b) => [a[0] - b[0], a[1] - b[1], a[2] - b[2], a[3] - b[3]],
    mul: (a, b) => [a[0] * b[0], a[1] * b[1], a[2] * b[2], a[3] * b[3]],
    scale: (a, s) => [a[0] * s, a[1] * s, a[2] * s, a[3] * s],
    addScaled: (a, b, s) => [a[0] + b[0] * s, a[1] + b[1] * s, a[2] + b[2] * s, a[3] + b[3] * s],
    negate: (a) => [-a[0], -a[1], -a[2], -a[3]],
    dot: (a, b) => a[0] * b[0] + a[1] * b[1] + a[2] * b[2] + a[3] * b[3],
    length: (a) => Math.sqrt(Vec4.dot(a, a)),
    lengthSquared: (a) => Vec4.dot(a, a),
    distance: (a, b) => Vec4.length(Vec4.sub(a, b)),
    normalize: (a) => Vec4.scale(a, unit(Vec4.length(a))),
    lerp: (a, b, t) => [a[0] + (b[0] - a[0]) * t, a[1] + (b[1] - a[1]) * t, a[2] + (b[2] - a[2]) * t, a[3] + (b[3] - a[3]) * t],
    min: (a, b) => a.map((v, i) => Math.min(v, b[i])),
    max: (a, b) => a.map((v, i) => Math.max(v, b[i])),
    equals: (a, b, tolerance = 0) => a.every((v, i) => Math.abs(v - b[i]) <= tolerance),
  };

  lib.Vec2 = Object.freeze(Vec2);
  lib.Vec3 = Object.freeze(Vec3);
  lib.Vec4 = Object.freeze(Vec4);
}
