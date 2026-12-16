"""G01: a build configured with HANIYA_RENDER_OPENGL=OFF fetches no raylib or Dear ImGui, builds no
raylib target and links no OpenGL library into any executable or shared library."""
from pathlib import Path
import struct
import subprocess
import sys

GL = ("opengl32.dll", "glu32.dll", "libgl.so", "libegl.so", "libglx.so", "libopengl.so", "libglesv2")


def rva_to_offset(sections, rva):
    for virtual, size, raw in sections:
        if virtual <= rva < virtual + max(size, 1):
            return rva - virtual + raw
    return None


def pe_imports(path):
    data = path.read_bytes()
    if data[:2] != b"MZ":
        return []
    pe = struct.unpack_from("<I", data, 0x3C)[0]
    if data[pe:pe + 4] != b"PE\0\0":
        return []
    sections_count, = struct.unpack_from("<H", data, pe + 6)
    optional_size, = struct.unpack_from("<H", data, pe + 20)
    optional = pe + 24
    magic, = struct.unpack_from("<H", data, optional)
    directories = optional + (112 if magic == 0x20B else 96)
    table = optional + optional_size
    sections = []
    for i in range(sections_count):
        virtual_size, virtual, raw_size, raw = struct.unpack_from("<IIII", data, table + i * 40 + 8)
        sections.append((virtual, max(virtual_size, raw_size), raw))
    names = []

    def name_at(rva):
        offset = rva_to_offset(sections, rva)
        if offset is None:
            return None
        return data[offset:data.index(b"\0", offset)].decode("ascii", "replace")

    for index, stride, field in ((1, 20, 12), (13, 32, 4)):  # imports, delay-load imports
        rva, size = struct.unpack_from("<II", data, directories + index * 8)
        offset = rva_to_offset(sections, rva) if rva else None
        while offset is not None and offset + stride <= len(data):
            entry = data[offset:offset + stride]
            if entry == b"\0" * stride:
                break
            name = name_at(struct.unpack_from("<I", entry, field)[0])
            if name:
                names.append(name.lower())
            offset += stride
    return names


def elf_imports(path):
    try:
        out = subprocess.run(["readelf", "-d", str(path)], capture_output=True, text=True, check=False).stdout
    except FileNotFoundError:
        return None
    return [line.split("[", 1)[1].split("]", 1)[0].lower() for line in out.splitlines() if "(NEEDED)" in line]


def main(build):
    cache = (build / "CMakeCache.txt").read_text(encoding="utf8", errors="replace")
    if "HANIYA_RENDER_OPENGL:BOOL=OFF" not in cache:
        raise SystemExit("FAIL: the build was not configured with HANIYA_RENDER_OPENGL=OFF")
    deps = build / "_deps"
    fetched = sorted(p.name for p in deps.iterdir()) if deps.is_dir() else []
    bad = [name for name in fetched if name.startswith(("raylib", "imgui", "glfw"))]
    if bad:
        raise SystemExit(f"FAIL: fetched {bad}")
    targets = (build / "CMakeFiles" / "TargetDirectories.txt")
    if targets.is_file() and any(t in targets.read_text(encoding="utf8").lower() for t in ("/raylib.dir", "/editor_ui.dir", "/glfw.dir")):
        raise SystemExit("FAIL: a raylib, glfw or editor_ui target exists")
    checked = 0
    for path in build.rglob("*"):
        if deps in path.parents or not path.is_file():
            continue
        if path.suffix.lower() in (".exe", ".dll"):
            imports = pe_imports(path)
        elif path.suffix in (".so",) or (path.suffix == "" and path.stat().st_mode & 0o111 and path.read_bytes()[:4] == b"\x7fELF"):
            imports = elf_imports(path)
            if imports is None:
                continue
        else:
            continue
        checked += 1
        linked = [name for name in imports if name.startswith(GL)]
        if linked:
            raise SystemExit(f"FAIL: {path.relative_to(build)} links {linked}")
    if checked == 0:
        raise SystemExit("FAIL: no binaries found to check")
    print(f"no OpenGL: {checked} binaries checked, fetched {fetched}")


if __name__ == "__main__":
    main(Path(sys.argv[1]).resolve())
