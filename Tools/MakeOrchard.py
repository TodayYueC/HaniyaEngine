"""Rebuild Orchard from the repo or any working directory (Python 3, no dependencies)."""

import json
import random
import struct
import zlib
from functools import lru_cache
from pathlib import Path


SAMPLES = Path(__file__).resolve().parents[1] / "Samples"
ART = SAMPLES / "Art"
INK, BARK, WOOD, HONEY = "452D40", "84443B", "BD6944", "F2AB5D"
CREAM, LIGHT = "FFE3A0", "FFF8DA"
GRASS, SHADE, LEAF = "97CC59", "65AE55", "337F53"
RED, PINK = "F04143", "FF8B69"


@lru_cache(None)
def rgba(color):
    return bytes.fromhex(color + "FF")


class Canvas:
    def __init__(self, width, height):
        self.w, self.h = width, height
        self.rows = [[bytes(4)] * width for _ in range(height)]

    def box(self, x, y, w, h, color):
        left, right = max(0, x), min(self.w, x + w)
        if left >= right:
            return
        for j in range(max(0, y), min(self.h, y + h)):
            self.rows[j][left:right] = [rgba(color)] * (right - left)

    def oval(self, x, y, rx, ry, color):
        for j in range(-ry, ry + 1):
            i = rx
            while i * i * ry * ry + j * j * rx * rx > rx * rx * ry * ry:
                i -= 1
            self.box(x - i, y + j, 2 * i + 1, 1, color)

    def save(self, name):
        def chunk(tag, data):
            return (struct.pack(">I", len(data)) + tag + data
                    + struct.pack(">I", zlib.crc32(tag + data)))

        header = struct.pack(">IIBBBBB", self.w, self.h, 8, 6, 0, 0, 0)
        pixels = b"".join(b"\0" + b"".join(row) for row in self.rows)
        (ART / (name + ".png")).write_bytes(
            b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", header)
            + chunk(b"IDAT", zlib.compress(pixels, 9)) + chunk(b"IEND", b""))


def sprite(name, pattern, palette):
    rows = pattern.split()
    image = Canvas(len(rows[0]), len(rows))
    for y, row in enumerate(rows):
        assert len(row) == image.w, row
        for x, key in enumerate(row):
            if key != ".":
                image.box(x, y, 1, 1, palette[key])
    if name == "pip":
        courier_sheet(image).save(name)
    else:
        image.save(name)


def courier_sheet(base):
    """Eight idle frames above eight running frames. The scarf trails to the left."""
    sheet = Canvas(base.w * 8, base.h * 2)
    clear = bytes(4)
    for index in range(16):
        phase = index % 8
        running = index >= 8
        frame = [row[:] for row in base.rows]
        if running:
            stride = (0, 1, 2, 1, 0, -1, -2, -1)[phase]
            for y in (15, 16):
                feet = frame[y]
                frame[y] = [clear] * base.w
                for x, color in enumerate(feet):
                    if color != clear:
                        dx = -stride if x < 7 else stride
                        frame[y][x+dx] = color
            if phase in (1, 2, 5, 6):
                # Compress the torso by one pixel and lift the heels.
                frame[13:] = frame[14:] + [[clear] * base.w]
            if phase in (2, 3, 6, 7):
                for y in range(9, 13):
                    frame[y][:3] = base.rows[y+1][:3]
        else:
            if phase in (2, 3, 4):
                frame = [[clear] * base.w] + frame[:base.h-1]
            if phase == 7:
                for x in (5, 6, 10, 11):
                    frame[6][x] = rgba(LIGHT)
        for y, row in enumerate(frame):
            left = phase * base.w
            sheet.rows[(index//8)*base.h+y][left:left+base.w] = row
    return sheet


def sprites():
    # Pip, a lop-eared courier with a knotted scarf and a tiny sprout.
    sprite("pip", """
        ...###.....gg...
        ..#wwc#..ggG....
        ..#wpc#.gG.###..
        ..#wpc####wwww#.
        ...#wwwwww#ppc#.
        ..#wwwwwwww#cc#.
        .#www##www###c#.
        .#www##www##w#..
        .#wppwww#wwwp#..
        ..#cwwwwwwww#...
        .##r########....
        #rr#rrrrrrr#....
        ###wc#ttt#wc#...
        ..#cc#yty#cc#...
        ...##TTTTT##....
        ...#cc###cc#....
        ....##...##.....
        ................
    """, {"#": INK, "w": LIGHT, "c": "F0C18B", "p": PINK, "r": RED,
          "g": "B7E94E", "G": "267B46", "t": "28B3AB", "T": "235169", "y": CREAM})
    sprite("sunapple", """
        .........###..
        ....##.##gg#..
        .....##ggG#...
        ...###h###..w.
        ..#prr#rrr#...
        .#pwwprrrrr#..
        .#pwwrrrrrr#..
        .#prrrrrrrr#..
        .#rrrrrrrrd#..
        ..#rrrrrrdd#..
        ..#drrrddd#...
        ...#dd#dd#....
        ....##.##.....
        ..............
    """, {"#": INK, "g": "AAE43A", "G": LEAF, "h": WOOD, "w": LIGHT,
          "p": PINK, "r": RED, "d": "B51C43"})


def tree():
    t = Canvas(44, 48)
    t.oval(22, 42, 19, 5, "477D46")
    t.oval(22, 41, 12, 4, "285548")
    for y in range(29, 44):
        r = 5 + max(0, y - 39)
        t.box(22 - r, y, 2 * r + 1, 1, INK)
        t.box(23 - r, y, 2 * r - 2, 1, BARK)
        t.box(24 - r, y, 3, 1, WOOD)
    t.box(22, 37, 2, 5, INK)
    lobes = [(12, 25, 11), (29, 24, 13), (22, 29, 10), (13, 15, 10),
             (29, 15, 10), (21, 11, 11)]
    for x, y, r in lobes:
        t.oval(x, y, r + 1, r, "244740")
    rng = random.Random(54)
    for x, y, r in lobes:
        t.oval(x, y, r, r - 1, "22634D")
        t.oval(x - 1, y - 2, r - 1, r - 3, "2C9150")
        t.oval(x - 2, y - 4, r - 3, r - 5, "70BF41")
        for _ in range(8):
            a, b = rng.randint(-6, 4), rng.randint(-6, 4)
            c = "BAE44B" if b < -2 else "51AE43"
            t.box(x + a, y + b, 2, 1, c)
            t.box(x + a + 2, y + b - 1, 1, 1, c)
    for x, y in [(7, 24), (19, 31), (34, 22), (22, 12), (31, 10)]:
        t.oval(x, y, 2, 2, "184E45")
        t.box(x - 1, y - 1, 3, 2, "FFAE36")
        t.box(x - 1, y + 1, 2, 1, "DF6540")
        t.box(x - 1, y - 1, 1, 1, CREAM)
    t.save("citrus")


def farmstand():
    s = Canvas(48, 44)
    s.oval(24, 39, 23, 4, "497944")
    for x in (6, 38):
        s.box(x, 13, 5, 28, INK)
        s.box(x + 1, 14, 2, 26, WOOD)
    s.box(5, 26, 38, 14, INK)
    for x in range(6, 42, 6):
        s.box(x, 28, 5, 11, WOOD)
        s.box(x, 30, 1, 8, HONEY)
        s.box(x + 2, 36, 1, 1, BARK)
    for i in range(9):
        x = 10 + i * 3
        y = 25 - i % 3
        s.oval(x, y, 3, 3, INK)
        s.oval(x, y, 2, 2, [RED, "EF9729", SHADE][i % 3])
        s.box(x - 1, y - 1, 1, 1, LIGHT)
    s.box(3, 26, 42, 4, INK)
    s.box(4, 27, 40, 2, HONEY)
    for j in range(12):
        w = 15 + j * 2 // 3
        s.box(23 - w, 4 + j, 2 * w + 2, 1, INK)
        if j:
            for i in range(-4, 5):
                a = (2 * i - 1) * w // 9
                b = (2 * i + 1) * w // 9
                s.box(24 + a, 4 + j, b - a, 1, (RED if i % 2 else LIGHT))
    for i in range(9):
        x = 4 + 5 * i
        s.oval(x, 16, 3, 4, INK)
        s.box(x - 2, 14, 5, 3, RED if i % 2 else LIGHT)
        s.box(x - 1, 17, 3, 2, "B82A43" if i % 2 else CREAM)
    # A heart-shaped crest over the counter.
    for y, w in enumerate([3, 4, 4, 3, 2, 1, 0]):
        s.box(23 - w, y + 30, w * 2 + 3, 1, INK)
        s.box(24 - w, y + 30, w * 2 + 1, 1, LIGHT)
    s.box(23, 30, 3, 1, INK)
    s.save("farmstand")


# Design coordinates are half-resolution, including the reserved HUD bands.
ROUTE = [(48, 136), (104, 136), (104, 74), (186, 74), (186, 136),
         (302, 136), (302, 202), (382, 202), (382, 136), (428, 136), (428, 74)]
TREES = [(53, 76), (298, 69), (345, 78), (146, 132), (342, 137),
         (102, 191), (55, 202), (172, 199), (428, 199)]


def landscape():
    rng = random.Random(421)
    pick = rng.randrange
    m = Canvas(480, 270)
    m.box(0, 26, 480, 219, GRASS)
    for _ in range(480):
        m.oval(pick(480), pick(26, 245), pick(4, 21), pick(2, 9),
               rng.choice(["A2D45C", "8AC457", GRASS]))
    for _ in range(2500):
        x, y = pick(480), pick(26, 245)
        c = rng.choice(["75B951", "BFE862", SHADE])
        m.box(x, y, 2, 1, c)
        m.box(x + 2, y - 1, 1, 1, c)
    for _ in range(110):
        x, y = pick(12, 464), pick(40, 234)
        for _ in range(3):
            a, b = x + pick(-6, 7), y + pick(-4, 5)
            m.box(a, b, 1, 4, LEAF)
            m.box(a - 2, b + 2, 2, 1, SHADE)
            m.oval(a, b, 2, 2, rng.choice([LIGHT, "FFD742", "FF9C99"]))
            m.box(a, b, 1, 1, WOOD)

    # Build rounded switchbacks, then scatter gravel only on the trail.
    sand = "F6CB82"
    for radius, color in [(21, SHADE), (20, "C38A54"), (18, "E6AF6B"), (16, sand)]:
        for (x, y), (u, v) in zip(ROUTE, ROUTE[1:]):
            m.box(x - radius, min(y, v), 2 * radius + 1, abs(y - v), color)
            m.box(x, y - radius, u - x, 2 * radius + 1, color)
            m.oval(x, y, radius, radius, color)
            m.oval(u, v, radius, radius, color)
    for _ in range(4900):
        x, y = pick(480), pick(270)
        if m.rows[y][x] == rgba(sand):
            m.box(x, y, pick(1, 5), pick(1, 3), rng.choice([CREAM, "EAB571"]))

    # Stepped cut banks, foam and lily pads. The only crossing is the bridge.
    for y in range(26, 245):
        x = 224 + (0, 2, 4, 2, 0, -2, -4, -2)[y // 9 % 8]
        for offset, color in enumerate([LEAF, BARK, WOOD, HONEY, "1E7E8B", "66E2D0", "36BDCA"]):
            m.box(x + offset, y, 44 - 2 * offset, 1, color)
        m.box(x + pick(7, 29), y, pick(2, 9), 1, rng.choice(["72E7DC", "2EAFBF"]))
    for x, y in [(242, 55), (251, 62), (237, 95), (251, 179), (244, 209), (236, 216)]:
        m.oval(x, y + 1, 6, 4, "16778A")
        m.oval(x, y, 6, 4, LEAF)
        m.oval(x - 1, y - 1, 5, 3, GRASS)
        m.box(x + 1, y, 6, 1, "36BDCA")
        if y % 2:
            m.oval(x, y - 3, 3, 2, "FF99AE")
            m.box(x - 1, y - 5, 2, 2, LIGHT)
    m.box(211, 114, 70, 47, INK)
    for x in range(212, 281, 7):
        m.box(x, 116, 6, 41, WOOD)
        m.box(x, 116, 5, 38, HONEY)
        m.box(x, 121, 1, 30, CREAM)
        m.box(x + 3, pick(124, 141), 1, 8, WOOD)
        for y in (124, 149):
            m.box(x + 2, y, 2, 2, BARK)

    def fence(left, right, y, step):
        m.box(left, y, right - left, 6, BARK)
        m.box(left, y + 1, right - left, 3, HONEY)
        for x in range(left, right + 1, step):
            m.box(x - 3, y - 4, 7, 14, INK)
            m.box(x - 2, y - 3, 5, 12, WOOD)
            m.box(x - 2, y - 3, 5, 3, CREAM)
            m.box(x, y + 2, 1, 2, BARK)

    for y in (114, 154):
        fence(213, 279, y, 22)
    for y in (33, 234):
        fence(12, 212, y, 20)
        fence(278, 468, y, 19)
    for x in (3, 477):
        for y in range(29, 250, 11):
            m.oval(x, y, 13, 10, "225749")
            m.oval(x, y - 2, 12, 8, LEAF)
            m.oval(x - 2, y - 5, 8, 4, SHADE)
            m.box(x + (6 if x == 3 else -6), y - 4, 3, 2, CREAM)
    # Trim the HUD bands and round the corners against the dark fence backing.
    m.rows = m.rows[26:245]
    m.h = len(m.rows)
    for i, width in enumerate([5, 3, 2, 1, 1]):
        for row in (m.rows[i], m.rows[-1-i]):
            row[:width] = row[-width:] = [bytes(4)] * width
    m.save("meadow")


def level():
    entities = []

    def rect(name, x, y, w, h, image=None, **props):
        entity = dict(id=name, kind="rect", position=[2*x, 2*y, 0],
                      size=[2*w, 2*h, 1], color="#FFFFFF" if image else "#203D42", **props)
        if image:
            entity["texture"] = f"Art/{image}.png"
        entities.append(entity)

    # The opaque terrain covers the collision proxies for banks and fences.
    for name, x, y, w, h in [
        ("north", 240, 34, 480, 16), ("south", 240, 237, 480, 16),
        ("west", 8, 136, 16, 202), ("east", 472, 136, 16, 202),
        ("upstream", 246, 73, 48, 94), ("downstream", 246, 199, 48, 92)
    ]:
        rect(name, x, y, w, h, body="static")
    rect("meadow", 240, 135.5, 480, 219, "meadow")
    for i, (x, y) in enumerate(TREES, 1):
        rect(f"tree{i}", x, y, 44, 48, "citrus", body="static")
    for i, point in enumerate((2, 4, 5, 7, 9), 1):
        rect(f"apple{i}", *ROUTE[point], 21, 21, "sunapple", trigger="collect")
    rect("goal", *ROUTE[-1], 48, 44, "farmstand", trigger="finish")
    rect("player", *ROUTE[0], 24, 27, "pip", body="kinematic",
         animation=dict(columns=8, rows=2, idle=dict(first=0, count=8, ticks=12),
                        move=dict(first=8, count=8, ticks=5), faceMotion=True))
    replay = []
    for (x, y), (u, v) in zip(ROUTE, ROUTE[1:]):
        ticks = (abs(u-x) + abs(v-y)) // 2  # Four display pixels per tick.
        replay.append(dict(ticks=ticks, right=(u-x)//(2*ticks), forward=(y-v)//(2*ticks)))

    def lines(items):
        return ",\n".join("    " + json.dumps(item, separators=(",", ":")) for item in items)

    (SAMPLES / "Orchard.json").write_text(
        '{\n  "version":1, "revision":0,\n  "entities":[\n' + lines(entities) + "\n  ]\n}\n",
        encoding="utf-8", newline="\n")
    (SAMPLES / "Orchard.replay.json").write_text(
        "[\n" + lines(replay) + "\n]\n", encoding="utf-8", newline="\n")


if __name__ == "__main__":
    ART.mkdir(parents=True, exist_ok=True)
    sprites()
    tree()
    farmstand()
    landscape()
    level()
