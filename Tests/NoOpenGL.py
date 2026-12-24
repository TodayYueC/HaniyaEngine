"""Check configured inputs, static link maps and runtime imports, including staged files."""
from pathlib import Path
import json
import re
import struct
import subprocess
import sys

GL = ("opengl32.dll", "glu32.dll", "libgl.so", "libegl.so", "libglx.so", "libopengl.so", "libglesv2")
BACKEND = re.compile(r"raylib|glfw|imgui_impl_opengl|glad(?:_gl)?[./_]|opengl32|lib(?:gl|egl|glx|opengl)\.")
SYMBOL = re.compile(r"(?<![A-Za-z0-9])(?:gl(?!TF)[A-Z]\w*|wgl[A-Z]\w*|egl[A-Z]\w*)\b")


def check_input(text, tools):
    # An MSVC string literal is not an import. Keep inspecting the owning object.
    if "??_C@" in text:
        text = re.sub(r"\?\?_C@\S+", "", text)
    lower = text.lower()
    if BACKEND.search(lower) or SYMBOL.search(text) or (
            tools and re.search(r"imgui|editor_ui|sdl3|vulkan|haniya_(?:audio|gpu|renderer|platform)\b", lower)):
        raise ValueError(f"forbidden dependency: {text.strip()[:200]}")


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
        out = subprocess.run(["readelf", "-d", str(path)], capture_output=True, text=True, check=True).stdout
    except FileNotFoundError:
        raise SystemExit("FAIL: readelf required for ELF binaries")
    return [line.split("[", 1)[1].split("]", 1)[0].lower() for line in out.splitlines() if "(NEEDED)" in line]


def main(build, stage=None):
    cache = (build / "CMakeCache.txt").read_text(encoding="utf8", errors="replace")
    if not re.search(r"^HANIYA_RENDER_OPENGL:BOOL=(OFF|NO|FALSE|0)$", cache, re.M | re.I):
        raise SystemExit("FAIL: the build was not configured with HANIYA_RENDER_OPENGL=OFF")
    deps = build / "_deps"
    fetched = sorted(p.name for p in deps.iterdir()) if deps.is_dir() else []
    tools = not re.search(r"^HANIYA_RENDER_VULKAN:BOOL=(ON|YES|TRUE|1)$", cache, re.M | re.I)
    for name in fetched:
        check_input(name, tools)
    for line in (build/"targets.tsv").read_text(encoding="utf8").splitlines():
        check_input(line, tools)
    maps = list(build.glob("*.map"))
    if not maps and sys.platform in ("win32", "linux"):
        raise SystemExit("FAIL: no link maps")
    for path in maps:
        with path.open(encoding="utf8", errors="replace") as lines:
            for line in lines:
                check_input(line, tools)
    targets = (build / "CMakeFiles" / "TargetDirectories.txt")
    if targets.is_file():
        for line in targets.read_text(encoding="utf8").splitlines():
            check_input(Path(line).name, tools)
    root = stage or build
    checked = 0
    for path in root.rglob("*"):
        # Sources of others come first: one of them has a link that Windows does not open.
        if (not stage and (deps in path.parents or "CMakeFiles" in path.parts)) or not path.is_file():
            continue
        if stage:
            check_input(path.relative_to(stage).as_posix(), tools)
        if path.suffix.lower() in (".exe", ".dll"):
            imports = pe_imports(path)
        elif ".so" in path.suffixes or not path.suffix:
            with path.open("rb") as f:
                if f.read(4) != b"\x7fELF":
                    continue
            imports = elf_imports(path)
        else:
            continue
        checked += 1
        if stage and path.name in ("player", "player.exe"):
            # Games that write shaders while they run say so, and come with the compiler; see Cook.md.
            own = json.loads((path.parent / "project.haniya").read_text(encoding="utf8")) if (path.parent / "project.haniya").is_file() else {}
            compiler = own.get("built", {}).get("shaderCompiler", False)
            if any(re.search(r"imgui|glfw|raylib" if compiler else r"slang|imgui|glfw|raylib", name, re.I) for name in imports):
                raise SystemExit(f"FAIL: player has development/legacy imports: {imports}")
            binary = path.read_bytes().lower()
            for folder in (build, Path(__file__).resolve().parents[1], Path.home()):
                for spelling in (folder.as_posix(), str(folder)):
                    prefix = spelling.lower()
                    if any(prefix.encode(codec) in binary for codec in ("utf-8", "utf-16le")):
                        raise SystemExit(f"FAIL: embedded build path in {path.name}: {folder}")
        for name in imports:
            check_input(name, tools)
        linked = [name for name in imports if name.startswith(GL)]
        if linked:
            raise SystemExit(f"FAIL: {path.relative_to(root)} links {linked}")
    if checked == 0:
        raise SystemExit("FAIL: no binaries found to check")
    print(f"no OpenGL: {checked} binaries, {len(maps)} maps checked, fetched {fetched}")


if __name__ == "__main__":
    check_input("imgui.cpp", False)
    check_input("??_C@_04KOKJIFOL@glTF@", True)  # MSVC string literal, not a GL entry point
    check_input("??_C@_0CN@JALCHFBP@module?3?5Vulkan?5development?5tool@ 00001000 Command.obj", True)
    for item, tools in [("imgui.cpp", True), ("imgui_impl_opengl3.cpp", False),
                        ("__imp_glBindTexture", False), ("SDL3-static", True)]:
        try:
            check_input(item, tools)
        except ValueError:
            continue
        raise RuntimeError(f"accepted {item}")
    main(*(Path(arg).resolve() for arg in sys.argv[1:]))
