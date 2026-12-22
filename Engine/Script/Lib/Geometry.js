// geometry.*: the generators of gen.* evaluated at once, and work on finished meshes.
(native, lib) => {
  "use strict";
  const geometry = {
    merge: (meshes, options = {}) => native.merge(meshes, options.separateSlots === true),
    normals: (mesh) => native.normals(mesh),
    tangents: (mesh) => native.tangents(mesh),
    raycast: (mesh, ray, options = {}) => native.raycast(mesh, ray.origin, ray.direction, options.maxDistance ?? Infinity, options.backFaces === true),
    transform: (mesh, transform) => {
      const m = Array.isArray(transform) ? transform : lib.Mat4.fromTransform(transform);
      return native.transform(mesh, m);
    },
  };
  for (const name of native.generators) geometry[name] = (params = {}) => native.generate(name, params);
  lib.geometry = Object.freeze(geometry);
}
