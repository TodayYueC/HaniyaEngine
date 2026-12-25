# The character of the animation tests, made and written by Blender 5.2 as GLB and FBX, and as COLLADA by this file:
#   blender --background --factory-startup --python walker.py -- <folder>
# 1.8 m tall, looking along +Z in the engine. "Walk" moves its root 1.2 m in each second with feet that stay where they
# stand; "Idle" breathes; "Wave" moves only the right arm; "Blink" is a shape.
import bpy, math, sys
from mathutils import Vector, Matrix

out = sys.argv[sys.argv.index("--") + 1]
bpy.ops.wm.read_factory_settings(use_empty=True)
scene = bpy.context.scene
scene.render.fps = 30
speed, period = 1.2, 30

# Bones: name, parent, head, tail. Blender: +Z up, the character looks along -Y and its left is +X.
bones = [("Root", None, (0, 0, 0), (0, -.2, 0)), ("Hips", "Root", (0, 0, .95), (0, 0, 1.08)), ("Spine", "Hips", (0, 0, 1.08), (0, 0, 1.25)),
         ("Chest", "Spine", (0, 0, 1.25), (0, 0, 1.47)), ("Neck", "Chest", (0, 0, 1.47), (0, 0, 1.56)), ("Head", "Neck", (0, 0, 1.56), (0, 0, 1.8))]
for s, x in (("L", 1), ("R", -1)):
    bones += [(f"Shoulder.{s}", "Chest", (.03 * x, 0, 1.43), (.17 * x, 0, 1.43)), (f"UpperArm.{s}", f"Shoulder.{s}", (.17 * x, 0, 1.43), (.3 * x, .01, 1.18)),
              (f"LowerArm.{s}", f"UpperArm.{s}", (.3 * x, .01, 1.18), (.4 * x, -.02, .95)), (f"Hand.{s}", f"LowerArm.{s}", (.4 * x, -.02, .95), (.44 * x, -.04, .82)),
              (f"UpperLeg.{s}", "Hips", (.1 * x, 0, .93), (.11 * x, -.015, .5)), (f"LowerLeg.{s}", f"UpperLeg.{s}", (.11 * x, -.015, .5), (.11 * x, .02, .09)),
              (f"Foot.{s}", f"LowerLeg.{s}", (.11 * x, .02, .09), (.11 * x, -.12, .025)), (f"Toe.{s}", f"Foot.{s}", (.11 * x, -.12, .025), (.11 * x, -.2, .025))]
data = bpy.data.armatures.new("Walker")
rig = bpy.data.objects.new("Walker", data)
scene.collection.objects.link(rig)
bpy.context.view_layer.objects.active = rig
bpy.ops.object.mode_set(mode="EDIT")
for name, parent, head, tail in bones:
    b = data.edit_bones.new(name)
    b.head, b.tail = head, tail
    b.parent = data.edit_bones[parent] if parent else None
    b.use_deform = name != "Root"
bpy.ops.object.mode_set(mode="OBJECT")

# The body: a skin around lines.
points, edges, radii = [], [], []
def chain(start, *steps):
    last = start
    for p, r in steps:
        points.append(p), radii.append(r)
        if last is not None: edges.append((last, len(points) - 1))
        last = len(points) - 1
    return last
hips = chain(None, ((0, 0, .95), (.15, .11)))
chest = chain(hips, ((0, 0, 1.1), (.13, .1)), ((0, 0, 1.25), (.15, .11)), ((0, 0, 1.4), (.16, .11)))
chain(chest, ((0, 0, 1.5), (.06, .06)), ((0, -.005, 1.58), (.075, .08)), ((0, -.01, 1.7), (.1, .115)), ((0, 0, 1.76), (.075, .085)))
for x in (1, -1):
    chain(chest, ((.17 * x, 0, 1.41), (.065, .065)), ((.24 * x, .005, 1.3), (.055, .055)), ((.3 * x, .01, 1.18), (.045, .045)), ((.36 * x, -.005, 1.06), (.042, .042)), ((.4 * x, -.02, .95), (.03, .035)), ((.43 * x, -.035, .87), (.028, .05)), ((.445 * x, -.045, .8), (.02, .035)))
    chain(hips, ((.1 * x, 0, .85), (.09, .1)), ((.108 * x, -.01, .68), (.08, .085)), ((.11 * x, -.015, .5), (.06, .065)), ((.11 * x, .005, .3), (.055, .06)), ((.11 * x, .02, .1), (.042, .045)), ((.11 * x, -.02, .06), (.045, .045)), ((.11 * x, -.13, .045), (.048, .035)), ((.11 * x, -.19, .04), (.04, .03)))
mesh = bpy.data.meshes.new("Body")
mesh.from_pydata(points, edges, [])
body = bpy.data.objects.new("Body", mesh)
scene.collection.objects.link(body)
bpy.context.view_layer.objects.active = body
body.select_set(True)
skin = body.modifiers.new("Skin", "SKIN")
skin.use_smooth_shade = True
for v, r in zip(mesh.skin_vertices[0].data, radii): v.radius = r
mesh.skin_vertices[0].data[0].use_root = True
body.modifiers.new("Smooth", "SUBSURF").levels = 2
for m in list(body.modifiers): bpy.ops.object.modifier_apply(modifier=m.name)
lowest = min(v.co.z for v in mesh.vertices)
for v in mesh.vertices: v.co.z = max(v.co.z - lowest, 0) if v.co.z < .12 else v.co.z

# Weights by distance to the bones, in which only close neighbours take part.
segments = {n: (Vector(h), Vector(t)) for n, p, h, t in bones if n != "Root"}
parents = {n: p for n, p, h, t in bones}
def away(p, seg):
    a, b = seg
    d = b - a
    return (p - a - d * max(0, min(1, (p - a).dot(d) / d.length_squared))).length
groups = {n: body.vertex_groups.new(name=n) for n in segments}
main = []
for v in mesh.vertices:
    near = {n: away(v.co, s) for n, s in segments.items() if not (n.endswith(".L") and v.co.x < -.005) and not (n.endswith(".R") and v.co.x > .005)}
    first = min(near, key=near.get)
    main.append(first)
    around = [first] + [n for n in near if parents[n] == first or parents[first] == n]
    w = {n: 1 / (near[n] + .012) ** 4 for n in around}
    top = sorted(w, key=w.get, reverse=True)[:4]
    total = sum(w[n] for n in top)
    for n in top:
        if w[n] / total > .01: groups[n].add([v.index], w[n] / total, "REPLACE")

looks = {}
for name, color, rough in (("Skin", (.8, .5, .36, 1), .6), ("Shirt", (.09, .3, .55, 1), .85), ("Trousers", (.16, .14, .12, 1), .9), ("Shoes", (.45, .12, .05, 1), .5), ("Hair", (.05, .03, .02, 1), .7)):
    m = bpy.data.materials.new(name)
    m.use_nodes = True
    b = m.node_tree.nodes["Principled BSDF"]
    b.inputs["Base Color"].default_value, b.inputs["Roughness"].default_value = color, rough
    looks[name] = len(mesh.materials)
    mesh.materials.append(m)
for f in mesh.polygons:
    f.use_smooth = True
    n, c = main[f.vertices[0]].split(".")[0], f.center
    f.material_index = looks["Hair" if n == "Head" and (c.z > 1.74 or (c.y > .03 and c.z > 1.6)) else "Skin" if n in ("Head", "Neck", "Hand") or (n == "LowerArm") else
                             "Shoes" if n in ("Foot", "Toe") or c.z < .12 else "Trousers" if "Leg" in n or (n == "Hips" and c.z < .98) else "Shirt"]
body.shape_key_add(name="Basis")
key = body.shape_key_add(name="Blink")
key.value = 0
for v in mesh.vertices:  # A nod of the brow, large enough to see and to measure.
    if main[v.index] == "Head" and v.co.y < -.05 and 1.64 < v.co.z < 1.74: key.data[v.index].co = v.co + Vector((0, -.025, -.02))
body.parent = rig
body.modifiers.new("Armature", "ARMATURE").object = rig

# Two-bone legs from where the feet should be.
rest = {b.name: b.matrix_local.copy() for b in data.bones}
def pose_all(frame, world):
    done = {}
    for name, parent, *_ in bones:
        m = world.get(name)
        if m is None: m = done[parent] @ rest[parent].inverted() @ rest[name] if parent else rest[name].copy()
        elif callable(m): m = m(done[parent] @ rest[parent].inverted() @ rest[name], done)
        done[name] = m
        local = rest[name].inverted() @ (rest[parent] @ done[parent].inverted() @ m if parent else m)
        p = rig.pose.bones[name]
        p.rotation_mode = "QUATERNION"
        q = local.to_quaternion()
        if frame > 0 and last.get(name) and q.dot(last[name]) < 0: q.negate()
        last[name] = q.copy()
        p.location, p.rotation_quaternion = local.to_translation(), q
        p.keyframe_insert("rotation_quaternion", frame=frame, group=name)
        if name in ("Root", "Hips"): p.keyframe_insert("location", frame=frame, group=name)
last = {}
def turn(axis, angle): return lambda m, done: m @ (m.inverted().to_3x3().to_4x4() @ Matrix.Rotation(angle, 4, axis) @ m.to_3x3().to_4x4())
def aim(m, to):  # Turns the bone so that it points along `to`.
    return Matrix.Translation(m.translation) @ (m.to_3x3() @ Vector((0, 1, 0))).rotation_difference(to).to_matrix().to_4x4() @ m.to_3x3().to_4x4()
def leg(world, s, foot, pitch):
    a, b = (segments[f"UpperLeg.{s}"][1] - segments[f"UpperLeg.{s}"][0]).length, (segments[f"LowerLeg.{s}"][1] - segments[f"LowerLeg.{s}"][0]).length
    def upper(m, done):
        d = foot - m.translation
        size = min(d.length, (a + b) * .9995)
        d.normalize()
        along = (a * a + size * size - b * b) / (2 * size)
        out = (Vector((0, -1, 0)) - d * -d.y).normalized()
        knee = d * along + out * math.sqrt(max(0, a * a - along * along))
        done["knee" + s] = m.translation + knee
        return aim(m, knee)
    world[f"UpperLeg.{s}"] = upper
    world[f"LowerLeg.{s}"] = lambda m, done: aim(Matrix.Translation(done["knee" + s]) @ m.to_3x3().to_4x4(), foot - done["knee" + s])
    world[f"Foot.{s}"] = lambda m, done: Matrix.Translation(foot) @ Matrix.Rotation(pitch, 4, "X") @ rest[f"Foot.{s}"].to_3x3().to_4x4()
def action(name, frames, at):
    act = bpy.data.actions.new(name)
    act.use_fake_user = True
    rig.animation_data_create().action = act
    last.clear()
    for f in range(frames + 1): pose_all(f, at(f / frames))
    act.frame_range = (0, frames)
    return act
stance = .6
def walk(t):
    y = -speed * t * period / 30
    turning = math.sin(2 * math.pi * t)
    w = {"Root": Matrix.Translation((0, y, 0)) @ rest["Root"], "Hips": Matrix.Translation((.02 * math.sin(2 * math.pi * t), y, -.035 + .015 * math.cos(4 * math.pi * (t - .05)))) @ rest["Hips"],
         "Chest": turn("Z", .12 * turning), "Head": turn("Z", -.1 * turning)}
    for s, x, phase in (("L", 1, 0), ("R", -1, .5)):
        p = (t + phase) % 1
        half = speed * stance / 2
        if p < stance:  # On the ground, where it stays while the root moves on.
            offset, height, pitch = -half + speed * p, 0, 0
            if p > .45: pitch = (p - .45) / .15 * .5; height = .045 * (p - .45) / .15
            if p < .08: pitch = -.25 * (1 - p / .08)
        else:
            k = (p - stance) / (1 - stance)
            e = k * k * (3 - 2 * k)
            offset, height, pitch = half - 2 * half * e, .045 * (1 - k) + .1 * math.sin(math.pi * k), .5 * (1 - k) ** 2 - .25 * k * k
        leg(w, s, Vector((.09 * x, y + offset + .02, .09 + height)), pitch)
        swing = math.cos(2 * math.pi * (t + phase))
        w[f"UpperArm.{s}"] = turn("X", .45 * swing)
        w[f"LowerArm.{s}"] = turn("X", -.25 + .15 * swing)
    return w
def idle(t):
    b = math.sin(2 * math.pi * t)
    w = {"Hips": Matrix.Translation((0, 0, -.01 + .004 * b)) @ rest["Hips"], "Chest": turn("X", .02 * b), "Head": turn("Z", .08 * math.sin(2 * math.pi * t))}
    for s, x in (("L", 1), ("R", -1)): leg(w, s, Vector((.11 * x, .02, .09)), 0)
    return w
def wave(t):
    up = min(1, t * 5, (1 - t) * 5)
    return {"UpperArm.R": turn("Y", 1.9 * up), "LowerArm.R": turn("Y", up * (.7 + .35 * math.sin(6 * math.pi * t)))}
acts = [action("Walk", period, walk), action("Idle", 60, idle), action("Wave", 45, wave)]
rig.animation_data.action = None
for name, a in zip(("Walk", "Idle", "Wave"), acts):
    track = rig.animation_data.nla_tracks.new()
    track.name = name
    track.strips.new(name, 0, a)
    if hasattr(track.strips[0], "action_slot") and a.slots: track.strips[0].action_slot = a.slots[0]
scene.frame_start, scene.frame_end = 0, 60
for p in rig.pose.bones: p.matrix_basis.identity()

bpy.ops.object.select_all(action="SELECT")
bpy.ops.export_scene.gltf(filepath=out + "/walker.glb", export_format="GLB", export_animation_mode="NLA_TRACKS", export_force_sampling=True, export_def_bones=False, export_optimize_animation_size=True, export_yup=True)
bpy.ops.export_scene.fbx(filepath=out + "/walker.fbx", bake_anim=True, bake_anim_use_nla_strips=True, bake_anim_use_all_actions=False, bake_anim_simplify_factor=0, add_leaf_bones=False)

# COLLADA, which Blender does not write any more.
mesh.calc_loop_triangles()
numbers = lambda list: " ".join(f"{v:.7g}" for v in list)
flat = lambda m: [m[r][c] for r in range(4) for c in range(4)]
def source(id, values, params, type="float", kind="float"):
    count = len(values) // (16 if type == "float4x4" else len(params))
    text = numbers(values) if kind == "float" else " ".join(values)
    return f'<source id="{id}"><{kind}_array id="{id}-array" count="{len(values)}">{text}</{kind}_array><technique_common><accessor source="#{id}-array" count="{count}" stride="{len(values) // max(1, count)}">' + "".join(f'<param name="{p}" type="{type}"/>' for p in params) + "</accessor></technique_common></source>"
srgb = lambda v: v * 12.92 if v <= .0031308 else 1.055 * v ** (1 / 2.4) - .055
sid = lambda n: n.replace(".", "_")
x = ['<?xml version="1.0" encoding="utf-8"?>', '<COLLADA xmlns="http://www.collada.org/2005/11/COLLADASchema" version="1.4.1"><asset><unit name="meter" meter="1"/><up_axis>Z_UP</up_axis></asset>', "<library_effects>"]
for m in mesh.materials: x.append(f'<effect id="{m.name}-effect"><profile_COMMON><technique sid="common"><lambert><diffuse><color>{numbers([srgb(v) for v in list(m.node_tree.nodes["Principled BSDF"].inputs["Base Color"].default_value)[:3]] + [1])}</color></diffuse></lambert></technique></profile_COMMON></effect>')
x.append("</library_effects><library_materials>")
for m in mesh.materials: x.append(f'<material id="{m.name}" name="{m.name}"><instance_effect url="#{m.name}-effect"/></material>')
x.append("</library_materials><library_geometries>")
def geometry(id, name, coords):
    x.append(f'<geometry id="{id}" name="{name}"><mesh>' + source(id + "-positions", [c for v in coords for c in v], "XYZ") + source(id + "-normals", [c for v in mesh.vertices for c in v.normal], "XYZ") +
             f'<vertices id="{id}-vertices"><input semantic="POSITION" source="#{id}-positions"/></vertices>')
    for i, m in enumerate(mesh.materials):
        t = [t for t in mesh.loop_triangles if t.material_index == i]
        x.append(f'<triangles material="{m.name}" count="{len(t)}"><input semantic="VERTEX" source="#{id}-vertices" offset="0"/><input semantic="NORMAL" source="#{id}-normals" offset="0"/><p>' + " ".join(str(v) for t in t for v in t.vertices) + "</p></triangles>")
    x.append("</mesh></geometry>")
geometry("Body-mesh", "Body", [v.co for v in mesh.vertices])
geometry("Blink-mesh", "Blink", [v.co for v in key.data])
order = [n for n in segments]
weights, pairs, counts = [], [], []
for v in mesh.vertices:
    own = [(order.index(body.vertex_groups[g.group].name), g.weight) for g in v.groups]
    counts.append(str(len(own)))
    for j, w in own: pairs += [str(j), str(len(weights))]; weights.append(w)
x.append("</library_geometries><library_controllers><controller id=\"Body-morph\"><morph source=\"#Body-mesh\" method=\"NORMALIZED\">" + source("Body-targets", ["Blink-mesh"], ["IDREF"], "IDREF", "IDREF") + source("Body-weights", [0], ["MORPH_WEIGHT"]) +
         '<targets><input semantic="MORPH_TARGET" source="#Body-targets"/><input semantic="MORPH_WEIGHT" source="#Body-weights"/></targets></morph></controller>')
x.append('<controller id="Body-skin"><skin source="#Body-morph"><bind_shape_matrix>1 0 0 0 0 1 0 0 0 0 1 0 0 0 0 1</bind_shape_matrix>' + source("Body-joints", [sid(n) for n in order], ["JOINT"], "name", "Name") +
         source("Body-binds", [c for n in order for c in flat(rest[n].inverted())], ["TRANSFORM"], "float4x4") + source("Body-skin-weights", weights, ["WEIGHT"]) +
         '<joints><input semantic="JOINT" source="#Body-joints"/><input semantic="INV_BIND_MATRIX" source="#Body-binds"/></joints>' +
         f'<vertex_weights count="{len(counts)}"><input semantic="JOINT" source="#Body-joints" offset="0"/><input semantic="WEIGHT" source="#Body-skin-weights" offset="1"/><vcount>{" ".join(counts)}</vcount><v>{" ".join(pairs)}</v></vertex_weights></skin></controller></library_controllers>')
ends, clips, start, lines = {n: ([], []) for n, *_ in bones}, [], 0, []
for t in rig.animation_data.nla_tracks: t.mute = True
for a, frames in zip(acts, (period, 60, 45)):
    rig.animation_data.action = a
    if a.slots: rig.animation_data.action_slot = a.slots[0]
    for p in rig.pose.bones: p.matrix_basis.identity()
    for f in range(frames + 1):
        scene.frame_set(f)
        for p in rig.pose.bones:
            ends[p.name][0].append(start + f / 30)
            ends[p.name][1].extend(flat(p.parent.matrix.inverted() @ p.matrix if p.parent else p.matrix))
    clips.append((a.name, start, start + frames / 30))
    start += frames / 30 + 1 / 30
x.append("<library_animations>")
for n, (times, values) in ends.items():
    i = "Anim-" + sid(n)
    x.append(f'<animation id="{i}">' + source(i + "-in", times, ["TIME"]) + source(i + "-out", values, ["TRANSFORM"], "float4x4") + source(i + "-way", ["LINEAR"] * len(times), ["INTERPOLATION"], "name", "Name") +
             f'<sampler id="{i}-sampler"><input semantic="INPUT" source="#{i}-in"/><input semantic="OUTPUT" source="#{i}-out"/><input semantic="INTERPOLATION" source="#{i}-way"/></sampler><channel source="#{i}-sampler" target="{sid(n)}/transform"/></animation>')
x.append("</library_animations><library_animation_clips>")
for name, a, b in clips: x.append(f'<animation_clip id="{name}" name="{name}" start="{a:.7g}" end="{b:.7g}">' + "".join(f'<instance_animation url="#Anim-{sid(n)}"/>' for n in ends) + "</animation_clip>")
x.append('</library_animation_clips><library_visual_scenes><visual_scene id="Scene"><node id="Walker" name="Walker">')
def joint(b):
    x.append(f'<node id="{sid(b.name)}" sid="{sid(b.name)}" name="{b.name}" type="JOINT"><matrix sid="transform">{numbers(flat(b.parent.matrix_local.inverted() @ b.matrix_local if b.parent else b.matrix_local))}</matrix>')
    for c in b.children: joint(c)
    x.append("</node>")
for b in data.bones:
    if not b.parent: joint(b)
x.append('<node id="Body" name="Body"><instance_controller url="#Body-skin"><skeleton>#Root</skeleton><bind_material><technique_common>' + "".join(f'<instance_material symbol="{m.name}" target="#{m.name}"/>' for m in mesh.materials) +
         '</technique_common></bind_material></instance_controller></node></node></visual_scene></library_visual_scenes><scene><instance_visual_scene url="#Scene"/></scene></COLLADA>')
open(out + "/walker.dae", "w", encoding="utf-8", newline="\n").write("\n".join(x))
print("vertices", len(mesh.vertices), "triangles", len(mesh.loop_triangles))
