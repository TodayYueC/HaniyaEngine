"""Rebuild the Starfall Brook diorama and its 60 Hz walking route."""
import json
import random
import struct
from math import cos, sin, tau
from pathlib import Path

SAMPLES = Path(__file__).resolve().parents[1] / "Samples"
MODELS = SAMPLES / "Models"
ROUTE = [(-6, 3), (-3, 3), (-3, 0), (0, 0), (3, 0), (3, -3), (6, -3), (6, -6)]
WOOD, BARK, CREAM = "BA6645", "59374A", "FFF0C9"
GOLD, INK, RED = "FFAE25", "262239", "E44742"


def linear(c):
    s = c / 255
    return s / 12.92 if s <= .04045 else ((s + .055) / 1.055) ** 2.4


class Mesh:
    def __init__(self):
        self.faces = {}

    def face(self, color, a, b, c, *rest):
        points = self.faces.setdefault(color, [])
        points.extend((a, b, c))
        for d in rest:
            points.extend((a, c, d))
            c = d

    def loft(self, colors, rings):
        # Rings increase from +X toward +Z (clockwise from above).
        n = len(rings[0])
        if len(set(rings[0])) > 1:
            self.face(colors[0], *rings[0])
        if len(set(rings[-1])) > 1:
            self.face(colors[-1], *reversed(rings[-1]))
        for col, low, high in zip(colors, rings, rings[1:]):
            for i in range(n):
                a, b, c, d = low[i-1], high[i-1], high[i], low[i]
                if b != c:
                    self.face(col, a, b, c)
                if a != d:
                    self.face(col, a, c, d)

    def round(self, x, y, z, w, h, d, color, n=8, profile=None):
        profile = profile or [(-.5, 0), (-.27, .86), (.12, 1), (.39, .67), (.5, 0)]
        angles = [tau*i/n for i in range(n)]
        rings = [[(x+w*r*cos(a)/2, y+h*t, z+d*r*sin(a)/2) for a in angles]
                 for t, r in profile]
        self.loft([color]*(len(rings)-1) if isinstance(color, str) else color, rings)

    def box(self, x, y, z, w, h, d, color, slope=0):
        self.loft([color], [[(x+i*w, y+k*h+i*w*slope, z+j*d)
                             for i, j in [(-.5, -.5), (.5, -.5), (.5, .5), (-.5, .5)]]
                            for k in (-.5, .5)])

    def export(self, name):
        # Non-indexed triangles: each flat facet owns its vertices.
        data = bytearray()
        views, accessors, materials, primitives = [], [], [], []
        for i, (color, points) in enumerate(self.faces.items()):
            start = len(data)
            for p in points:
                data.extend(struct.pack("<3f", *p))
            axes = list(zip(*struct.iter_unpack("<3f", memoryview(data)[start:])))
            views.append(dict(buffer=0, byteOffset=start, byteLength=len(data)-start, target=34962))
            accessors.append(dict(bufferView=i, componentType=5126, count=len(points),
                                  type="VEC3", min=list(map(min, axes)), max=list(map(max, axes))))
            rgb = list(map(linear, bytes.fromhex(color)))
            materials.append(dict(pbrMetallicRoughness=dict(baseColorFactor=rgb+[1],
                                                            metallicFactor=0, roughnessFactor=1)))
            primitives.append(dict(attributes={"POSITION": i}, material=i, mode=4))
        doc = dict(asset={"version": "2.0"}, scene=0, scenes=[dict(nodes=[0])],
                   nodes=[dict(mesh=0)], meshes=[dict(primitives=primitives)],
                   materials=materials, buffers=[dict(byteLength=len(data))],
                   bufferViews=views, accessors=accessors)
        text = json.dumps(doc, separators=(",", ":")).encode()
        text += b" " * (-len(text) % 4)
        header = struct.pack("<4s4I", b"glTF", 2, 28+len(text)+len(data), len(text), 0x4E4F534A)
        (MODELS / f"{name}.glb").write_bytes(header + text + struct.pack("<I4s", len(data), b"BIN\0") + data)
        bounds = [(min(a["min"][i] for a in accessors), max(a["max"][i] for a in accessors))
                  for i in range(3)]
        return ([round((a+b)/2, 5) for a, b in bounds], [round(b-a, 5) for a, b in bounds])


def fox():
    m = Mesh()
    fur = "F56C24"
    # Swept brush, ivory bib and a blue mountain scarf.
    for i, col in enumerate((fur, fur, CREAM)):
        m.round(.26+i*.19, .36+i*.15, -.27-i*.12, .5-i*.07, .46, .44, col)
    for s in (-1, 1):
        for z in (-.16, .18):
            m.round(s*.18, .13, z, .21, .26, .24, BARK)
    m.round(0, .44, 0, .69, .74, .65, fur)
    m.round(0, .42, .22, .44, .46, .26, CREAM)
    m.round(0, .69, 0, .82, .23, .77, "15668D")
    m.box(-.25, .54, .3, .15, .35, .09, "2ACAD2")
    m.round(0, .98, .04, 1.03, .79, .86, fur, 10)
    for s in (-1, 1):
        m.round(.31*s, 1.35, .03, .4, .54, .35, BARK, 4, [(-.5, 1), (.5, 0)])
        m.face("FF9B74", (.31*s-.11, 1.21, .18), (.31*s+.11, 1.21, .18),
               (.31*s, 1.53, .078))
        m.round(.21*s, .91, .31, .5, .36, .32, CREAM)
        m.round(.215*s, 1.065, .421, .108, .15, .085, INK)
        m.box(.215*s-.013, 1.096, .462, .033, .034, .02, "FFFFFF")
    m.round(0, .93, .439, .29, .22, .24, CREAM)
    m.round(0, .985, .547, .15, .105, .09, INK)
    return m


def star():
    m = Mesh()
    m.round(0, .045, 0, .94, .09, .94, "D47B29", 12, [(-.5, .86), (.5, 1)])
    m.round(0, .095, 0, .8, .03, .8, "FFE978", 12, [(-.5, 1), (.5, 1)])
    # The star's front normal points toward the follow camera.
    rim = []
    for i in range(10):
        r = .52 if i % 2 == 0 else .252
        x = -sin(tau*i/10)*r
        rim.append((.864*x, .78+cos(tau*i/10)*r, .504*x))
    for i, p in enumerate(rim):
        m.face(("FFF88A", GOLD)[i % 2], p, rim[(i+1) % 10], (-.1, .78, .18))
        m.face("FF8521", p, (.1, .78, -.18), rim[(i+1) % 10])
    return m


def lodge():
    m = Mesh()
    m.box(0, .74, 0, 2.55, 1.48, 2.1, "F1AB63")
    for s in (-1, 1):
        m.box(0, 1.47, s*1.05, 2.7, .15, .17, BARK)
        m.face(CREAM, (-s*1.31, 1.47, s*1.05), (s*1.31, 1.47, s*1.05), (0, 2.69, s*1.05))
        m.box(s*.8, 2.01, 0, 1.62, .22, 2.65, "90354B", -.92*s)
        for j in range(5):
            m.box(s*(.16+.32*j), 2.74-(.16+.32*j)*.92+.113, 0,
                  .32, .09, 2.66, (RED, "E95840")[j % 2], -.92*s)
        for z in (-.99, .99):
            m.box(s*1.23, .73, z, .17, 1.46, .18, BARK)
        m.box(s*.81, .86, 1.07, .57, .65, .1, BARK)
        m.box(s*.81, .86, 1.13, .43, .51, .06, "FFEE78")
        m.box(s*.81, .86, 1.17, .055, .55, .04, WOOD)
        m.box(s*.81, .86, 1.17, .48, .055, .04, WOOD)
        m.box(s*1.28, .87, 0, .09, .67, .81, BARK)
        m.box(s*1.33, .87, 0, .04, .5, .66, "FFEE78")
        m.box(s*1.36, .87, 0, .035, .52, .06, WOOD)
    m.box(0, .59, 1.07, .79, 1.18, .15, BARK)
    m.box(0, .55, 1.16, .61, 1.1, .07, "11767A")
    m.round(.2, .53, 1.22, .115, .115, .115, GOLD)
    m.box(0, .07, 1.37, 1.22, .14, .59, WOOD)
    m.box(0, 1.94, 1.075, .32, .32, .06, "167876")
    m.box(.86, 2.39, -.52, .41, 1.23, .43, BARK)
    m.box(.86, 3.01, -.52, .53, .16, .54, WOOD)
    return m


def spruce():
    m = Mesh()
    m.box(0, .46, 0, .26, .92, .26, BARK)
    for i, color in enumerate(("10505A", "14716C", "22917A", "58B988")):
        w = 1.84-i*.26
        m.round(0, 1.18+i*.51, 0, w, 1.43, w, color, 8, [(-.5, 1), (.5, 0)])
    return m


def level():
    rng = random.Random(724)
    entities = []

    def put(name, model, pos, size, **props):
        entities.append(dict(id=name, kind="box", model=f"Models/{model}.glb",
                             position=pos, size=size, color="#FFFFFF", **props))

    def scenery(name, mesh, **props):
        put(name, name, *mesh.export(name), **props)

    # Screen left foreground stays low; evergreens frame the far banks.
    ground = Mesh()
    for s in (-1, 1):
        ground.box(s*11.6, -.46, 0, 20.8, .92, 40, "83BF76")
    ground.box(0, -.45, 0, 2.4, .7, 40, "209CA9")
    for j in range(13):
        ground.box((j-6)*.24, -.025, 0, .228, .14, 2.56,
                   ("EBAC69", "D68A55", "FAC17C")[j % 3])
    for s in (-1, 1):
        for x in (-1.35, 0, 1.35):
            ground.box(x, .28, s*1.22, .17, .68, .17, BARK)
            ground.box(x, .63, s*1.22, .2, .09, .2, GOLD)
        ground.box(0, .39, s*1.22, 2.86, .11, .12, WOOD)
        water = Mesh()
        water.box(0, -.14, s*7.15, 2.4, .34, 12, "36BDCA")
        scenery("brookNorth" if s < 0 else "brookSouth", water, body="static")
    for _ in range(77):
        x, z = rng.uniform(-1, 1), rng.uniform(-11, 10)
        if abs(z) > 1.3:
            ground.box(x, .036, z, .055, .008, rng.uniform(.17, .62), rng.choice(("91F4DB", "67DED5")))

    # Sandstone path, with rough edges and little paired stepping stones.
    for k, ((x, z), (u, v)) in enumerate(zip(ROUTE, ROUTE[1:])):
        along = x != u
        for j in range(10):
            a, b = x+(u-x)*j/10, z+(v-z)*j/10
            if abs(a) < 1.55:
                continue
            width = rng.uniform(1.38, 1.68)
            ground.round(a, .009+j*.0003+k*.0001, b, .68 if along else width, .016,
                         width if along else .68, "F1CF88", 8, [(-.5, 1), (.5, 1)])
            if j % 3 == 1:
                ground.round(a+rng.uniform(-.21, .21), .023, b, .29, .018, .17, "DCA362", 6)
    for _ in range(375):
        x, z = rng.uniform(-12, 12), rng.uniform(-11, 9)
        if abs(x) < 1.27 or any(a-1 < x < u+1 and v-1 < z < b+1
                                for (a, b), (u, v) in zip(ROUTE, ROUTE[1:])):
            continue
        ground.round(x, -.005, z, rng.uniform(.4, 1.4), .019, .61,
                     rng.choice(("96C96E", "74B979", "A3CD73")), 6, [(-.5, 1), (.5, .8)])
        if rng.random() < .36:
            for dx in (-.12, 0, .13):
                ground.round(x+dx, .081, z+dx*.5, .145, .18, .14, "408F64", 4, [(-.5, 1), (.5, 0)])
            ground.round(x, .19, z, .14, .14, .14, rng.choice((CREAM, "FF8672", "FDE573")), 5)

    hills = Mesh()
    for x, z in [(x, -12) for x in range(-15, 17, 4)] + [(s*13, z) for s in (-1, 1) for z in range(-7, 10, 4)]:
        h = rng.uniform(3.4, 7)
        hills.round(x, h/2-.3, z, 8, h, 7, ["507D87", "738FA0", "B8D8D8", "FFF4DB"],
                    7, [(-.5, 1), (.12, .52), (.26, .35), (.29, .31), (.5, 0)])
    scenery("peaks", hills)

    for name, x, z, w, d in [("west", -9, -1, .2, 15), ("east", 9, -1, .2, 15),
                              ("north", 0, -8.5, 18, .2), ("south", 0, 6.5, 18, .2)]:
        fence = Mesh()
        fence.box(x, .33, z, w, .13, d, WOOD)
        for j in range(int(max(w, d))+1):
            a, b = (x, z-d/2+j) if d > w else (x-w/2+j, z)
            fence.box(a, .28, b, .18, .56, .18, BARK)
            fence.box(a, .58, b, .19, .065, .19, CREAM)
        scenery(name, fence, body="static")

    spruce().export("spruce")
    rock = Mesh()
    rock.round(0, .4, 0, 1.3, 1, 1, ["545971", "757890", "A1A2B4"], 7,
               [(-.5, .84), (-.2, 1), (.33, .79), (.5, .48)])
    rock.export("slate")
    for i, (x, z, h) in enumerate([
        (-8, .6, 2.6), (-7, -1, 3.6), (-5.4, -.8, 2.4), (-4, -4, 3.7),
        (-2, -3, 2.6), (-6, -5, 4), (-8, -6, 3), (-2, -7, 3.6),
        (2, -6.4, 3.1), (3.4, -7, 3.6), (8, -7, 3), (8, -4, 2.2),
        (6, .2, 3.1), (7.5, 1.4, 3.8), (4.6, 3.5, 2.2), (2, 5, 3),
        (-8, 5.6, 1.6), (-4, 5.8, 1.15), (-2, 5, 1.55)
    ]):
        w = round(.54*h, 3)
        put(f"pine{i}", "spruce", [x, h/2, z], [w, h, w], body="static")
        ground.round(x+.13, 0, z-.15, w, .014, w*.85, "45896C", 8, [(-.5, 1), (.5, .95)])
    for i, (x, z, w) in enumerate([
        (-6, .2, 1.3), (-4.9, 1, .7), (-1.55, 2.3, .65), (-1.5, -1.8, .84),
        (1.6, 2, .9), (1.8, -4, .93), (4.8, -1.2, 1.2), (5.5, -1.5, .55),
        (7.8, -2, 1), (-7, 4.7, .7), (-2.6, -5.6, 1.5), (3, 2.5, 1.1)
    ]):
        put(f"rock{i}", "slate", [x, round(.27*w, 3), z], [w, round(.6*w, 3), w], body="static")
        ground.round(x+.05, 0, z-.06, w*1.13, .015, w, "528F69", 7, [(-.5, 1), (.5, .95)])
    scenery("meadow", ground)
    star().export("star")
    for i in (1, 2, 3, 5, 6):
        x, z = ROUTE[i]
        put(f"star{i}", "star", [x, .64, z], [.88, 1.16, .88], trigger="collect")
    lodge().export("lodge")
    put("goal", "lodge", [6, 1.55, -6], [3.24, 3.1, 3], trigger="finish")
    fox().export("fox")
    put("player", "fox", [-6, .61, 3], [1.03, 1.16, .95], body="kinematic")

    camera = dict(projection="orthographic", span=9, follow="player",
                  position=[-7, 8, 12], target=[0, 0, 0])
    replay = []
    for (x, z), (u, v) in zip(ROUTE, ROUTE[1:]):
        distance = abs(u-x)+abs(v-z)
        replay.append(dict(ticks=15*distance, right=(u-x)//distance, forward=(z-v)//distance))

    def lines(items):
        return ",\n".join("    "+json.dumps(item, separators=(",", ":")) for item in items)

    (SAMPLES / "Valley.json").write_text(
        '{\n  "version":1, "revision":0,\n  "camera":'+json.dumps(camera)+
        ',\n  "entities":[\n'+lines(entities)+"\n  ]\n}\n", encoding="utf-8", newline="\n")
    (SAMPLES / "Valley.replay.json").write_text(
        "[\n"+lines(replay)+"\n]\n", encoding="utf-8", newline="\n")


if __name__ == "__main__":
    MODELS.mkdir(parents=True, exist_ok=True)
    level()
