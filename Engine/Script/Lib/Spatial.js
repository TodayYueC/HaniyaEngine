// Rotations, matrices, rays and boxes. Right-handed, +Y up, -Z forward, radians.
(native, lib) => {
  "use strict";
  const { Vec3, Scalar } = lib;

  const Quat = {
    identity: () => [0, 0, 0, 1],
    /** Applies b first, then a. */
    multiply: (a, b) => [
      a[3] * b[0] + a[0] * b[3] + a[1] * b[2] - a[2] * b[1],
      a[3] * b[1] - a[0] * b[2] + a[1] * b[3] + a[2] * b[0],
      a[3] * b[2] + a[0] * b[1] - a[1] * b[0] + a[2] * b[3],
      a[3] * b[3] - a[0] * b[0] - a[1] * b[1] - a[2] * b[2],
    ],
    invert: (q) => {
      const s = 1 / (q[0] * q[0] + q[1] * q[1] + q[2] * q[2] + q[3] * q[3]);
      return [-q[0] * s, -q[1] * s, -q[2] * s, q[3] * s];
    },
    normalize: (q) => {
      const length = Math.hypot(q[0], q[1], q[2], q[3]);
      return length > 0 ? [q[0] / length, q[1] / length, q[2] / length, q[3] / length] : [0, 0, 0, 1];
    },
    dot: (a, b) => a[0] * b[0] + a[1] * b[1] + a[2] * b[2] + a[3] * b[3],
    rotate: (q, v) => {
      const x = q[0], y = q[1], z = q[2], w = q[3];
      const tx = 2 * (y * v[2] - z * v[1]), ty = 2 * (z * v[0] - x * v[2]), tz = 2 * (x * v[1] - y * v[0]);
      return [v[0] + w * tx + y * tz - z * ty, v[1] + w * ty + z * tx - x * tz, v[2] + w * tz + x * ty - y * tx];
    },
    fromAxisAngle: (axis, angle) => {
      const n = Vec3.normalize(axis), s = Math.sin(angle / 2);
      return [n[0] * s, n[1] * s, n[2] * s, Math.cos(angle / 2)];
    },
    fromEuler: (x, y, z) => {
      const cx = Math.cos(x / 2), sx = Math.sin(x / 2), cy = Math.cos(y / 2), sy = Math.sin(y / 2), cz = Math.cos(z / 2), sz = Math.sin(z / 2);
      return [cy * sx * cz + sy * cx * sz, sy * cx * cz - cy * sx * sz, cy * cx * sz - sy * sx * cz, cy * cx * cz + sy * sx * sz];
    },
    toEuler: (q) => {
      const [x, y, z, w] = q;
      const sinX = Scalar.clamp(2 * (w * x - y * z), -1, 1);
      if (Math.abs(sinX) > 0.9999999) return [Math.asin(sinX), Math.atan2(2 * (w * y - x * z), 1 - 2 * (y * y + z * z)), 0];
      return [Math.asin(sinX), Math.atan2(2 * (x * z + w * y), 1 - 2 * (x * x + y * y)), Math.atan2(2 * (x * y + w * z), 1 - 2 * (x * x + z * z))];
    },
    fromTo: (from, to) => {
      const a = Vec3.normalize(from), b = Vec3.normalize(to), d = Vec3.dot(a, b);
      if (d < -0.999999) return Quat.fromAxisAngle(Math.abs(a[0]) < 0.9 ? Vec3.cross(a, [1, 0, 0]) : Vec3.cross(a, [0, 1, 0]), Math.PI);
      const c = Vec3.cross(a, b);
      return Quat.normalize([c[0], c[1], c[2], 1 + d]);
    },
    look: (direction, up = [0, 1, 0]) => {
      const back = Vec3.normalize(Vec3.negate(direction));
      let right = Vec3.cross(up, back);
      if (Vec3.length(right) < 1e-6) right = Vec3.cross(Math.abs(back[1]) < 0.9 ? [0, 1, 0] : [0, 0, -Math.sign(back[1])], back);
      right = Vec3.normalize(right);
      return fromBasis(right, Vec3.cross(back, right), back);
    },
    slerp: (a, b, t) => {
      let d = Quat.dot(a, b);
      const sign = d < 0 ? -1 : 1;
      d *= sign;
      let p = 1 - t, q = t;
      if (d < 0.9995) {
        const angle = Math.acos(d), s = Math.sin(angle);
        p = Math.sin(angle * (1 - t)) / s;
        q = Math.sin(angle * t) / s;
      }
      q *= sign;
      return Quat.normalize([a[0] * p + b[0] * q, a[1] * p + b[1] * q, a[2] * p + b[2] * q, a[3] * p + b[3] * q]);
    },
    angle: (a, b) => 2 * Math.acos(Math.min(1, Math.abs(Quat.dot(Quat.normalize(a), Quat.normalize(b))))),
  };

  // Rotation whose columns are the given orthonormal axes.
  const fromBasis = (x, y, z) => {
    const trace = x[0] + y[1] + z[2];
    let q;
    if (trace > 0) q = [y[2] - z[1], z[0] - x[2], x[1] - y[0], 1 + trace];
    else if (x[0] > y[1] && x[0] > z[2]) q = [1 + x[0] - y[1] - z[2], x[1] + y[0], z[0] + x[2], y[2] - z[1]];
    else if (y[1] > z[2]) q = [x[1] + y[0], 1 - x[0] + y[1] - z[2], y[2] + z[1], z[0] - x[2]];
    else q = [z[0] + x[2], y[2] + z[1], 1 - x[0] - y[1] + z[2], x[1] - y[0]];
    return Quat.normalize(q);
  };

  const Mat4 = {
    identity: () => [1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1],
    multiply: (a, b) => {
      const out = new Array(16);
      for (let c = 0; c < 16; c += 4)
        for (let r = 0; r < 4; r++) out[c + r] = a[r] * b[c] + a[4 + r] * b[c + 1] + a[8 + r] * b[c + 2] + a[12 + r] * b[c + 3];
      return out;
    },
    compose: (position, rotation, scale = [1, 1, 1]) => {
      const x = Vec3.scale(Quat.rotate(rotation, [1, 0, 0]), scale[0]);
      const y = Vec3.scale(Quat.rotate(rotation, [0, 1, 0]), scale[1]);
      const z = Vec3.scale(Quat.rotate(rotation, [0, 0, 1]), scale[2]);
      return [...x, 0, ...y, 0, ...z, 0, ...position, 1];
    },
    fromTransform: (t) => Mat4.compose(t.position ?? [0, 0, 0], t.rotation ?? [0, 0, 0, 1], t.scale ?? [1, 1, 1]),
    decompose: (m) => {
      const x = [m[0], m[1], m[2]], y = [m[4], m[5], m[6]], z = [m[8], m[9], m[10]];
      const sx = Vec3.length(x) * (Vec3.dot(x, Vec3.cross(y, z)) < 0 ? -1 : 1);  // A mirror goes to x.
      const nx = sx ? Vec3.scale(x, 1 / sx) : [1, 0, 0];
      return {
        position: [m[12], m[13], m[14]],
        rotation: fromBasis(nx, Vec3.normalize(y), Vec3.normalize(z)),
        scale: [sx, Vec3.length(y), Vec3.length(z)],
      };
    },
    transpose: (m) => [m[0], m[4], m[8], m[12], m[1], m[5], m[9], m[13], m[2], m[6], m[10], m[14], m[3], m[7], m[11], m[15]],
    invert: (m) => {
      const [a, b, c, d, e, f, g, h, i, j, k, l, n, o, p, q] = m;
      const s0 = a * f - b * e, s1 = a * g - c * e, s2 = a * h - d * e, s3 = b * g - c * f, s4 = b * h - d * f, s5 = c * h - d * g;
      const t0 = i * o - j * n, t1 = i * p - k * n, t2 = i * q - l * n, t3 = j * p - k * o, t4 = j * q - l * o, t5 = k * q - l * p;
      const det = s0 * t5 - s1 * t4 + s2 * t3 + s3 * t2 - s4 * t1 + s5 * t0;
      if (!det) return null;
      const r = 1 / det;
      return [
        (f * t5 - g * t4 + h * t3) * r, (c * t4 - b * t5 - d * t3) * r, (o * s5 - p * s4 + q * s3) * r, (k * s4 - j * s5 - l * s3) * r,
        (g * t2 - e * t5 - h * t1) * r, (a * t5 - c * t2 + d * t1) * r, (p * s2 - n * s5 - q * s1) * r, (i * s5 - k * s2 + l * s1) * r,
        (e * t4 - f * t2 + h * t0) * r, (b * t2 - a * t4 - d * t0) * r, (n * s4 - o * s2 + q * s0) * r, (j * s2 - i * s4 - l * s0) * r,
        (f * t1 - e * t3 - g * t0) * r, (a * t3 - b * t1 + c * t0) * r, (o * s1 - n * s3 - p * s0) * r, (i * s3 - j * s1 + k * s0) * r,
      ];
    },
    transformPoint: (m, p) => {
      const w = m[3] * p[0] + m[7] * p[1] + m[11] * p[2] + m[15];
      return [
        (m[0] * p[0] + m[4] * p[1] + m[8] * p[2] + m[12]) / w,
        (m[1] * p[0] + m[5] * p[1] + m[9] * p[2] + m[13]) / w,
        (m[2] * p[0] + m[6] * p[1] + m[10] * p[2] + m[14]) / w,
      ];
    },
    transformDirection: (m, d) => [
      m[0] * d[0] + m[4] * d[1] + m[8] * d[2],
      m[1] * d[0] + m[5] * d[1] + m[9] * d[2],
      m[2] * d[0] + m[6] * d[1] + m[10] * d[2],
    ],
    lookAt: (eye, target, up = [0, 1, 0]) => {
      const inverse = Quat.invert(Quat.look(Vec3.sub(target, eye), up));
      return Mat4.compose(Quat.rotate(inverse, Vec3.negate(eye)), inverse);
    },
    perspective: (fovY, aspect, near, far) => {
      const f = 1 / Math.tan(fovY / 2);
      return [f / aspect, 0, 0, 0, 0, f, 0, 0, 0, 0, far / (near - far), -1, 0, 0, (near * far) / (near - far), 0];
    },
    orthographic: (width, height, near, far) =>
      [2 / width, 0, 0, 0, 0, 2 / height, 0, 0, 0, 0, 1 / (near - far), 0, 0, 0, near / (near - far), 1],
  };

  const Ray = {
    of: (origin, direction) => ({ origin: [...origin], direction: Vec3.normalize(direction) }),
    at: (ray, distance) => Vec3.addScaled(ray.origin, ray.direction, distance),
    fromCamera: (camera, lens, x, y, aspect) => {
      const u = 2 * x - 1, v = 1 - 2 * y;
      const rotation = camera.rotation ?? [0, 0, 0, 1], position = camera.position ?? [0, 0, 0];
      if (lens.projection) {
        // The line through two depths, from the plane of the eye on.
        const back = Mat4.invert(lens.projection), a = Mat4.transformPoint(back, [u, v, 0.25]), b = Mat4.transformPoint(back, [u, v, 0.5]);
        const along = Vec3.scale(Vec3.sub(b, a), 1 / (a[2] - b[2]));
        return Ray.of(Vec3.add(position, Quat.rotate(rotation, Vec3.addScaled(a, along, a[2]))), Quat.rotate(rotation, along));
      }
      if (lens.orthographic) {
        const half = (lens.height ?? 10) / 2;
        return { origin: Vec3.add(position, Quat.rotate(rotation, [u * half * aspect, v * half, 0])), direction: Quat.rotate(rotation, [0, 0, -1]) };
      }
      const t = Math.tan((lens.fovY ?? 1) / 2);
      return Ray.of(position, Quat.rotate(rotation, [u * t * aspect, v * t, -1]));
    },
    plane: (ray, point, normal) => {
      const along = Vec3.dot(ray.direction, normal);
      if (!along) return null;
      const t = Vec3.dot(Vec3.sub(point, ray.origin), normal) / along;
      return t >= 0 ? t : null;
    },
    sphere: (ray, center, radius) => {
      const o = Vec3.sub(ray.origin, center), a = Vec3.dot(ray.direction, ray.direction);
      const b = Vec3.dot(o, ray.direction), root = b * b - a * (Vec3.dot(o, o) - radius * radius);
      if (root < 0) return null;
      const s = Math.sqrt(root), near = (-b - s) / a, far = (s - b) / a;
      return near >= 0 ? near : far >= 0 ? far : null;
    },
    box: (ray, box) => {
      let near = 0, far = Infinity;
      for (let i = 0; i < 3; i++) {
        const d = ray.direction[i], o = ray.origin[i];
        if (!d) {
          if (o < box.min[i] || o > box.max[i]) return null;
          continue;
        }
        const a = (box.min[i] - o) / d, b = (box.max[i] - o) / d;
        near = Math.max(near, Math.min(a, b));
        far = Math.min(far, Math.max(a, b));
      }
      return near <= far ? near : null;
    },
    triangle: (ray, a, b, c) => {
      const ab = Vec3.sub(b, a), ac = Vec3.sub(c, a), p = Vec3.cross(ray.direction, ac), det = Vec3.dot(ab, p);
      if (!det) return null;
      const s = Vec3.sub(ray.origin, a), u = Vec3.dot(s, p) / det, q = Vec3.cross(s, ab), v = Vec3.dot(ray.direction, q) / det;
      if (u < 0 || v < 0 || u + v > 1) return null;
      const t = Vec3.dot(ac, q) / det;
      return t >= 0 ? t : null;
    },
  };

  const Box3 = {
    empty: () => ({ min: [Infinity, Infinity, Infinity], max: [-Infinity, -Infinity, -Infinity] }),
    fromPoints: (points) => {
      const min = [Infinity, Infinity, Infinity], max = [-Infinity, -Infinity, -Infinity];
      const flat = typeof points[0] === "number";
      const count = flat ? points.length / 3 : points.length;
      for (let i = 0; i < count; i++)
        for (let k = 0; k < 3; k++) {
          const v = flat ? points[i * 3 + k] : points[i][k];
          if (v < min[k]) min[k] = v;
          if (v > max[k]) max[k] = v;
        }
      return { min, max };
    },
    fromCenter: (center, size) => ({ min: Vec3.addScaled(center, size, -0.5), max: Vec3.addScaled(center, size, 0.5) }),
    isEmpty: (box) => !(box.min[0] <= box.max[0] && box.min[1] <= box.max[1] && box.min[2] <= box.max[2]),
    center: (box) => Vec3.lerp(box.min, box.max, 0.5),
    size: (box) => (Box3.isEmpty(box) ? [0, 0, 0] : Vec3.sub(box.max, box.min)),
    union: (a, b) => ({ min: Vec3.min(a.min, b.min), max: Vec3.max(a.max, b.max) }),
    include: (box, point) => ({ min: Vec3.min(box.min, point), max: Vec3.max(box.max, point) }),
    grow: (box, amount) => ({ min: box.min.map((v) => v - amount), max: box.max.map((v) => v + amount) }),
    contains: (box, point) => point.every((v, i) => v >= box.min[i] && v <= box.max[i]),
    intersects: (a, b) => a.min.every((v, i) => v <= b.max[i] && a.max[i] >= b.min[i]),
    transform: (box, m) => {
      if (Box3.isEmpty(box)) return Box3.empty();
      const corners = [];
      for (let i = 0; i < 8; i++)
        corners.push(Mat4.transformPoint(m, [(i & 1 ? box.max : box.min)[0], (i & 2 ? box.max : box.min)[1], (i & 4 ? box.max : box.min)[2]]));
      return Box3.fromPoints(corners);
    },
  };

  lib.Quat = Object.freeze(Quat);
  lib.Mat4 = Object.freeze(Mat4);
  lib.Ray = Object.freeze(Ray);
  lib.Box3 = Object.freeze(Box3);
}
