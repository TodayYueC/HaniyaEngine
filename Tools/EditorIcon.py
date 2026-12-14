"""Generate the HaniyaEngine window mark, PNG data and Windows resource. No UI logo."""
from pathlib import Path
import struct
import sys
import zlib


# Two opposing folds around one continuous channel. Coordinates on a 64-unit grid.
facets = [
    ([(9,23),(34,8),(45,15),(20,30)], (115,244,225), (63,202,223)),
    ([(9,23),(20,30),(20,37),(9,30)], (49,151,182), (32,97,164)),
    ([(20,30),(45,15),(45,22),(20,37)], (47,157,197), (62,207,223)),
    ([(55,41),(30,56),(19,49),(44,34)], (88,154,254), (103,120,244)),
    ([(55,41),(44,34),(44,27),(55,34)], (149,212,255), (104,168,255)),
    ([(44,34),(19,49),(19,42),(44,27)], (146,225,255), (92,164,252)),
]


def pixel(x,y):
    dx = max(0,abs(x-32)-18)
    dy = max(0,abs(y-32)-18)
    if dx*dx+dy*dy > 13*13:
        return None
    for poly, a, b in reversed(facets):
        signs = [(x-u)*(q-v)-(y-v)*(p-u) for (u,v),(p,q) in zip(poly,poly[1:]+poly[:1])]
        if min(signs) >= 0 or max(signs) <= 0:
            t = (x+y)/128
            return tuple(int(u+(v-u)*t) for u,v in zip(a,b))
    return (19,26,39)


def chunk(key,data):
    return struct.pack(">I",len(data))+key+data+struct.pack(">I",zlib.crc32(key+data))


def png(side):
    rows = bytearray()
    samples = max(2,128//side)
    offsets = [(i+.5)/samples for i in range(samples)]
    for y in range(side):
        rows.append(0)
        for x in range(side):
            colors = [rgb for dy in offsets for dx in offsets
                      if (rgb := pixel((x+dx)*64/side,(y+dy)*64/side))]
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
with (out/"WindowIcon.hpp").open("w",encoding="ascii") as f:
    f.write("#pragma once\nnamespace haniya::studio {\n")
    for side in (16,32,64):
        f.write(f"inline constexpr unsigned char icon{side}[]={{")
        f.write(",".join(map(str,images[side])))
        f.write("};\n")
    f.write("}\n")
