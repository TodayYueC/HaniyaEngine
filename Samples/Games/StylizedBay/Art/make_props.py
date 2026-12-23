"""Models the props of Stylized Bay in Blender and exports them as .glb.

    blender --background --factory-startup --python make_props.py

Original work of this repository, under its MIT license. Forward is +Y here, which glTF turns into -Z."""
from math import cos, pi, sin
from pathlib import Path

import bmesh
import bpy

OUT = Path(__file__).resolve().parents[1] / "Props"


def color(hex_code):
    channel = [int(hex_code[i:i + 2], 16) / 255 for i in (0, 2, 4)]
    return [c / 12.92 if c <= 0.04045 else ((c + 0.055) / 1.055) ** 2.4 for c in channel] + [1]


def material(name, hex_code, glow=0.0):
    m = bpy.data.materials.get(name)
    if m:
        return m
    m = bpy.data.materials.new(name)
    m.use_nodes = True
    shader = m.node_tree.nodes["Principled BSDF"]
    shader.inputs["Base Color"].default_value = color(hex_code)
    shader.inputs["Roughness"].default_value = 0.85
    if glow:
        shader.inputs["Emission Color"].default_value = color(hex_code)
        shader.inputs["Emission Strength"].default_value = glow
    return m


def add(name, mesh, mat, parent=None, location=(0, 0, 0), rotation=(0, 0, 0), smooth=False):
    thing = bpy.data.objects.new(name, mesh)
    bpy.context.scene.collection.objects.link(thing)
    mesh.materials.append(mat)
    thing.location, thing.rotation_euler, thing.parent = location, rotation, parent
    for face in mesh.polygons:
        face.use_smooth = smooth
    return thing


def shape(name, make, bevel=0.0):
    mesh, b = bpy.data.meshes.new(name), bmesh.new()
    make(b)
    if bevel:
        bmesh.ops.bevel(b, geom=b.edges[:], offset=bevel, segments=2, profile=0.6, affect="EDGES")
    bmesh.ops.recalc_face_normals(b, faces=b.faces)
    b.to_mesh(mesh)
    b.free()
    return mesh


def box(size, bevel=0.0):
    def make(b):
        bmesh.ops.create_cube(b, size=1)
        bmesh.ops.scale(b, vec=size, verts=b.verts)
    return shape("box", make, bevel)


def rod(radius, length, top=None, sides=12, bevel=0.0):
    return shape("rod", lambda b: bmesh.ops.create_cone(b, cap_ends=True, segments=sides, radius1=radius,
                                                        radius2=radius if top is None else top, depth=length), bevel)


def ball(radius, squash=1.0, u=16, v=10):
    def make(b):
        bmesh.ops.create_uvsphere(b, u_segments=u, v_segments=v, radius=radius)
        bmesh.ops.scale(b, vec=(1, 1, squash), verts=b.verts)
    return shape("ball", make)


def ring(radius, tube, sides=20, around=8):
    def make(b):
        rows = [[b.verts.new(((radius + tube * cos(j * 2 * pi / around)) * cos(i * 2 * pi / sides),
                              (radius + tube * cos(j * 2 * pi / around)) * sin(i * 2 * pi / sides),
                              tube * sin(j * 2 * pi / around))) for j in range(around)] for i in range(sides)]
        for i in range(sides):
            for j in range(around):
                a, c = rows[i], rows[(i + 1) % sides]
                b.faces.new((a[j], c[j], c[(j + 1) % around], a[(j + 1) % around]))
    return shape("ring", make)


def lathe(profile, sides=14):
    """Turns (radius, height) pairs around the z axis."""
    def make(b):
        rows = [[b.verts.new((r * cos(i * 2 * pi / sides), r * sin(i * 2 * pi / sides), z)) for i in range(sides)] for r, z in profile]
        for low, high in zip(rows, rows[1:]):
            for i in range(sides):
                b.faces.new((low[i], low[(i + 1) % sides], high[(i + 1) % sides], high[i]))
        b.faces.new(rows[0][::-1])
        b.faces.new(rows[-1])
    return shape("lathe", make)


# Half width, keel and gunwale height of the hull along its length, 0 at the stern and 1 at the bow.
STATIONS, LENGTH = 15, 4.4


def section(t, inset=0.0):
    half = (0.62 + 0.42 * sin(min(t * 1.35 + 0.35, 1.7))) * (1 - max(0, (t - 0.55) / 0.45) ** 2.2) + 0.03
    keel = -0.42 + 0.62 * max(0, (t - 0.6) / 0.4) ** 2 + 0.1 * max(0, 0.2 - t) / 0.2
    rim = 0.34 + 0.42 * max(0, (t - 0.35) / 0.65) ** 1.7 + 0.06 * max(0, 0.3 - t) / 0.3
    y = (t - 0.5) * LENGTH * (1 - inset * 0.12)
    half, keel = max(half - inset, 0.012), keel + inset * 1.3
    points = []
    for i in range(9):
        a = pi * i / 8
        side, down = -cos(a), sin(a) ** 0.72
        points.append((half * (abs(side) ** 0.8) * (1 if side >= 0 else -1), y, rim + (keel - rim) * down))
    return points


def hull(inset, flip):
    def make(b):
        rows = [[b.verts.new(p) for p in section(i / (STATIONS - 1), inset)] for i in range(STATIONS)]
        for low, high in zip(rows, rows[1:]):
            for j in range(8):
                face = (low[j], low[j + 1], high[j + 1], high[j])
                b.faces.new(face[::-1] if flip else face)
        b.faces.new(rows[0] if flip else rows[0][::-1])
    mesh, b = bpy.data.meshes.new("hull"), bmesh.new()
    make(b)
    b.to_mesh(mesh)
    b.free()
    return mesh


def floor(height, inset):
    """Boards across the hull, above the water outside."""
    def reach(t):
        points = section(t, inset)[4:]
        for low, high in zip(points, points[1:]):
            if low[2] <= height <= high[2]:
                return low[0] + (high[0] - low[0]) * (height - low[2]) / max(high[2] - low[2], 1e-6)
        return 0.0

    def make(b):
        ends = [0.015 + 0.93 * i / 13 for i in range(14)]
        for a, c in zip(ends, ends[1:]):
            y0, y1 = (a - 0.5) * LENGTH + 0.008, (c - 0.5) * LENGTH - 0.008
            corners = [(-reach(a), y0), (reach(a), y0), (reach(c), y1), (-reach(c), y1)]
            top, under = [b.verts.new((x, y, height)) for x, y in corners], [b.verts.new((x, y, height - 0.03)) for x, y in corners]
            b.faces.new(top)
            b.faces.new(under[::-1])
            for i in range(4):
                b.faces.new((under[i], under[(i + 1) % 4], top[(i + 1) % 4], top[i]))
    return shape("floor", make)


def tube(points, radius, sides=6):
    """A round bar along points, for the gunwale and handles."""
    from mathutils import Vector
    points = [Vector(p) for p in points]

    def make(b):
        rows = []
        for i, p in enumerate(points):
            ahead = (points[min(i + 1, len(points) - 1)] - points[max(i - 1, 0)]).normalized()
            across = ahead.cross(Vector((0, 0, 1)))
            across = across.normalized() if across.length > 1e-3 else Vector((1, 0, 0))
            up = across.cross(ahead)
            rows.append([b.verts.new(p + (across * cos(j * 2 * pi / sides) + up * sin(j * 2 * pi / sides)) * radius) for j in range(sides)])
        for low, high in zip(rows, rows[1:]):
            for j in range(sides):
                b.faces.new((low[j], low[(j + 1) % sides], high[(j + 1) % sides], high[j]))
        b.faces.new(rows[0][::-1])
        b.faces.new(rows[-1])
    return shape("tube", make)


def cloth(corners, bulge, stripes):
    """A triangular sail that bellies out to one side; returns one mesh per colour."""
    from mathutils import Vector
    a, b_, c = (Vector(p) for p in corners)
    parts = []
    for pick in range(2):
        def make(b, pick=pick):
            n = 12
            def at(i, j):
                u, v = i / n, j / n * (1 - i / n)
                p = a + (c - a) * u + (b_ - a) * v
                return p + Vector((bulge * sin(pi * min(u, 1)) * sin(pi * min(j / n, 1)) + 0.02, 0, 0))
            for i in range(n):
                if (i * stripes // n) % 2 != pick:
                    continue
                for j in range(n):
                    quad = [b.verts.new(at(*q)) for q in ((i, j), (i, j + 1), (i + 1, j + 1), (i + 1, j))]
                    b.faces.new(quad if i < n - 1 else quad[:3])
            bmesh.ops.remove_doubles(b, verts=b.verts, dist=1e-4)
        parts.append(shape("sail", make))
    return parts


def boat():
    red, cream, wood = material("HullRed", "c8452f"), material("Cream", "f4e6c8"), material("Wood", "9a6238")
    dark, coral, glow = material("DarkWood", "5b3a26"), material("Coral", "ee7f5a"), material("LampGlow", "ffc766", 4)
    root = add("Boat", hull(0.0, False), red, smooth=True)
    add("Inside", hull(0.07, True), wood, root, smooth=True)
    rim = [section(i / (STATIONS - 1), 0.03) for i in range(STATIONS)]
    add("Gunwale", tube([r[0] for r in rim] + [r[8] for r in reversed(rim)], 0.055), cream, root, smooth=True)
    add("Transom", tube([rim[0][0], rim[0][8]], 0.055), cream, root, smooth=True)
    add("Floor", floor(0.08, 0.05), dark, root)
    for y, width in ((-1.2, 1.55), (0.35, 1.8)):
        add("Bench", box((width, 0.3, 0.06), 0.012), wood, root, (0, y, 0.24))
    add("Mast", rod(0.055, 3.3, 0.035, 10), dark, root, (0, 0.62, 1.55), smooth=True)
    add("Boom", rod(0.035, 1.75, 0.025, 8), dark, root, (0, -0.24, 0.92), (pi / 2, 0, 0), smooth=True)
    for mesh, mat in zip(cloth(((0, 0.56, 0.98), (0, -1.0, 0.98), (0, 0.6, 3.05)), 0.3, 6), (cream, coral)):
        add("Sail", mesh, mat, root, smooth=True)
    pennant = shape("pennant", lambda b: b.faces.new([b.verts.new(p) for p in ((0, 0.62, 3.2), (0, 0.62, 3.0), (0, 0.12, 3.08))]))
    add("Pennant", pennant, red, root)
    add("Rudder", box((0.05, 0.4, 0.62), 0.015), dark, root, (0, -2.32, 0.02))
    add("Tiller", rod(0.028, 0.95, 0.02, 8), dark, root, (0, -1.85, 0.46), (pi / 2 + 0.12, 0, 0))
    add("BowPost", rod(0.03, 0.6, sides=8), dark, root, (0, 1.98, 0.98))
    add("BowLamp", ball(0.11, 1.15, 12, 8), glow, root, (0, 1.98, 1.36), smooth=True)
    add("BowCap", rod(0.13, 0.09, 0.03, 10), dark, root, (0, 1.98, 1.5))
    return root


def lantern():
    wood, dark, brass = material("Wood", "9a6238"), material("DarkWood", "5b3a26"), material("Brass", "d9a441")
    glow, float_red = material("LanternGlow", "ffb648", 5), material("FloatRed", "d8503a")
    root = add("Lantern", ring(0.42, 0.13), float_red, location=(0, 0, 0), smooth=True)
    add("Deck", rod(0.4, 0.06, sides=20), wood, root, (0, 0, 0.05))
    add("Base", rod(0.24, 0.08, 0.2, 8), dark, root, (0, 0, 0.14))
    add("Glass", lathe([(0.15, 0), (0.2, 0.1), (0.2, 0.3), (0.13, 0.42)], 12), glow, root, (0, 0, 0.18), smooth=True)
    for i in range(6):
        a = i * pi / 3
        add("Bar", rod(0.013, 0.46, sides=6), dark, root, (0.205 * cos(a), 0.205 * sin(a), 0.39))
    add("Roof", rod(0.27, 0.2, 0.06, 8), brass, root, (0, 0, 0.71))
    add("Knob", ball(0.055, 1, 10, 6), brass, root, (0, 0, 0.84), smooth=True)
    add("Handle", tube([(0.17 * cos(t * pi / 10), 0, 0.84 + 0.17 * sin(t * pi / 10)) for t in range(11)], 0.014), brass, root, smooth=True)
    return root


def barrel():
    wood, dark = material("Wood", "9a6238"), material("Iron", "4b4a55")
    root = add("Barrel", lathe([(0.3, 0), (0.36, 0.2), (0.385, 0.45), (0.36, 0.7), (0.3, 0.9)], 14), wood, smooth=False)
    for z, r in ((0.17, 0.355), (0.73, 0.355)):
        add("Hoop", ring(r, 0.022, 20, 6), dark, root, (0, 0, z), smooth=True)
    return root


def crate():
    wood, light = material("DarkWood", "5b3a26"), material("PaleWood", "c08a52")
    root = add("Crate", box((0.72, 0.72, 0.62)), light, location=(0, 0, 0.34))
    for x in (-1, 1):
        for y in (-1, 1):
            add("Post", box((0.09, 0.09, 0.7), 0.01), wood, root, (x * 0.36, y * 0.36, 0))
        for z in (-0.29, 0.29):
            add("Rail", box((0.72, 0.05, 0.09), 0.01), wood, root, (0, x * 0.38, z))
            add("Rail", box((0.05, 0.72, 0.09), 0.01), wood, root, (x * 0.38, 0, z))
    return root


def main():
    OUT.mkdir(exist_ok=True)
    for name, make in {"boat": boat, "lantern": lantern, "barrel": barrel, "crate": crate}.items():
        bpy.ops.wm.read_factory_settings(use_empty=True)
        make()
        bpy.ops.export_scene.gltf(filepath=str(OUT / f"{name}.glb"), export_format="GLB", export_yup=True, export_apply=True,
                                  export_animations=False, export_texcoords=False)
        print(name, (OUT / f"{name}.glb").stat().st_size)


main()
