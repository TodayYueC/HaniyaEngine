"""Generate the HaniyaEngine window mark, PNG data and Windows resource. No UI logo."""
from pathlib import Path
import struct
import sys
import zlib
from functools import lru_cache


def outline(start, *curves):
    points = [start]
    for bx,by,cx,cy,dx,dy in curves:
        ax,ay = points[-1]
        for i in range(1,41):
            t = i/40
            u = 1-t
            points.append((ax*u**3 + 3*bx*u*u*t + 3*cx*u*t*t + dx*t**3,
                           ay*u**3 + 3*by*u*u*t + 3*cy*u*t*t + dy*t**3))
    return list(zip(points,points[1:]+points[:1]))


# One swift in two pen gestures. The unpainted interval is part of the silhouette.
wing = outline((12,22), (32,20,47,25,55,41), (50,48,46,49,41,50),
               (35,37,26,29,12,22))
flight = outline((16,71), (34,60,44,58,55,46), (64,36,72,37,77,41),
                 (81,41,84,42,88,43), (75,46,72,51,68,58),
                 (62,68,51,79,32,84), (43,76,50,65,52,59),
                 (43,65,31,69,16,71))


@lru_cache(None)
def spans(y):
    result = []
    for path in (wing,flight):
        xs = sorted(a+(c-a)*(y-b)/(d-b) for (a,b),(c,d) in path if (b>y)!=(d>y))
        result.extend(zip(xs[::2],xs[1::2]))
    return result


def pixel(x,y):
    if (abs(x-50)/48)**4 + (abs(y-50)/48)**4 > 1:
        return None
    if any(a<=x<=b for a,b in spans(y)):
        return (250,247,236)
    if (x-64)**2+(y-24)**2 <= 6**2:
        return (244,175,101)
    return (27,29,34)


def chunk(key,data):
    return struct.pack(">I",len(data))+key+data+struct.pack(">I",zlib.crc32(key+data))


def png(side):
    rows = bytearray()
    samples = max(4,192//side)
    offsets = [(i+.5)/samples for i in range(samples)]
    for y in range(side):
        rows.append(0)
        for x in range(side):
            colors = [rgb for dy in offsets for dx in offsets
                      if (rgb := pixel((x+dx)*100/side,(y+dy)*100/side))]
            rgb = [sum(c)//len(colors) for c in zip(*colors)] if colors else [0,0,0]
            rows.extend(rgb+[round(255*len(colors)/samples**2)])
    header = struct.pack(">IIBBBBB",side,side,8,6,0,0,0)
    return (b"\x89PNG\r\n\x1a\n"+chunk(b"IHDR",header)+chunk(b"IDAT",zlib.compress(rows,9))
            +chunk(b"IEND",b""))


out = Path(sys.argv[1])
out.mkdir(exist_ok=True,parents=True)
images = {side:png(side) for side in (16,24,32,48,64,128)}
directory = bytearray(struct.pack("<HHH",0,1,len(images)))
offset = 6+len(images)*16
for side,data in images.items():
    directory.extend(struct.pack("<BBBBHHII",side,side,0,0,1,32,len(data),offset))
    offset += len(data)
(out/"HaniyaEngine.ico").write_bytes(directory+b"".join(images.values()))
(out/"HaniyaEngine.png").write_bytes(images[128])
(out/"Small.png").write_bytes(images[16])
with (out/"WindowIcon.hpp").open("w",encoding="ascii") as f:
    f.write("#pragma once\nnamespace haniya::studio {\n")
    for side in (16,32,64):
        f.write(f"inline constexpr unsigned char icon{side}[]={{")
        f.write(",".join(map(str,images[side])))
        f.write("};\n")
    f.write("}\n")
