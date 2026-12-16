"""Keep the desktop notice filename compatible with existing v1 archives."""
from pathlib import Path
import sys

external = Path(sys.argv[1])
output = Path(sys.argv[2])
# Inclusive, one-based ranges. End-of-file licenses include both alternatives.
sections = {
    "cgltf.h": [(6720, 6744), (7060, None)],
    "dirent.h": [(1, 93)],
    "glad.h": [(2041, 2069)],
    "jar_mod.h": [(1, 1)],
    "jar_xm.h": [(1, 12)],
    "m3d.h": [(1, 28)],
    "par_shapes.h": [(2135, None)],
    "qoi.h": [(1, 5)],
    "qoa.h": [(1, 5)],
    "qoaplay.c": [(1, 34)],
    "rl_gputex.h": [(27, 44)],
    "rprand.h": [(41, 58)],
    "sdefl.h": [(52, 97)],
    "sinfl.h": [(53, 98)],
    "tinyobj_loader_c.h": [(1, 27)],
    "vox_loader.h": [(1, 27)],
}
for name, start in {
    "dr_flac.h": 12495, "dr_mp3.h": 4789, "dr_wav.h": 8774,
    "miniaudio.h": 92592, "msf_gif.h": 679, "stb_image.h": 7950,
    "stb_image_resize2.h": 10563, "stb_image_write.h": 1686,
    "stb_perlin.h": 390, "stb_rect_pack.h": 585, "stb_truetype.h": 5041,
    "stb_vorbis.c": 5546,
}.items():
    sections[name] = [(start, None)]

parts = []
for name, ranges in sorted(sections.items()):
    lines = (external / name).read_text(encoding="utf-8").splitlines()
    parts.append(f"--- {name} ---")
    for start, end in ranges:
        if len(lines) < (end or start):
            raise ValueError(f"Review license range for {name}")
        parts.append("\n".join(lines[start - 1:end]))
for label, license_file in zip(("stb", "cgltf", "dr_libs"), sys.argv[3:]):
    license_path = Path(license_file)
    parts.append(f"--- {label} / {license_path.name} ---")
    parts.append(license_path.read_text(encoding="utf-8"))
output.write_text("\n\n".join(parts) + "\n", encoding="utf-8")
