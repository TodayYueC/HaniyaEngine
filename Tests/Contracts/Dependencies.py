"""Guard A02 leaf targets. Do not confuse build order with link dependencies."""
from pathlib import Path
import re

root = Path(__file__).resolve().parents[2]
base = root/"Engine/Base"
public = base/"include"


def check_target(source):
    source = re.sub(r'#[^\n]*', '', source)
    for command, body in re.findall(
            r'\b(target_link_libraries|target_sources|target_include_directories|add_library|add_dependencies)\s*\(([^)]*)\)',
            source, re.I):
        args = body.replace('"','').split()
        if not args or args[0] != "haniya_base":
            continue
        for token in args[1:]:
            if token in ("PUBLIC","PRIVATE","INTERFACE","STATIC"):
                continue
            if command.lower() == "add_dependencies":
                raise ValueError("Base build order -> " + token)
            if command.lower() == "target_link_libraries":
                raise ValueError("Base link -> " + token)
            if token.startswith("$" + "{CMAKE_CURRENT_SOURCE_DIR}/"):
                token = token.split("/",1)[1]
            target = (root/token).resolve()
            allowed = public if command.lower()=="target_include_directories" else base
            if not target.is_relative_to(allowed):
                raise ValueError(f"Base -> {command} -> {token}")


def check_headers(file, text):
    for name in re.findall(r'^\s*#\s*include\s*[<"]([^">]+)', text, re.M):
        if re.fullmatch('[a-z0-9_]+',name):
            continue  # Standard library headers
        candidates = [(directory/name).resolve() for directory in (file.parent, public)]
        allowed = public if file.is_relative_to(public) else base
        if not any(p.is_relative_to(allowed) and p.is_file() for p in candidates):
            raise ValueError(f"Base -> {file.relative_to(root)} -> {name}")


def rejects(fn, *args):
    try:
        fn(*args)
    except ValueError as error:
        if "Base" in str(error) and " -> " in str(error):
            return
    raise RuntimeError("dependency guard accepted forbidden edge")


if __name__ == "__main__":
    check_target((root/"CMakeLists.txt").read_text(encoding="utf8"))
    for path in base.rglob("*"):
        if path.suffix in (".h",".hpp",".cpp",".inl",".cc"):
            check_headers(path,path.read_text(encoding="utf8"))
    rejects(check_target, "target_link_libraries(haniya_base PRIVATE Presentation)")
    rejects(check_target, "add_dependencies(haniya_base haniya_editor)")
    rejects(check_headers,public/"Public.hpp",'#include "../Base.cpp"')
    rejects(check_headers,base/"Base.cpp",'#include "../../Graphics/Viewport.hpp"')
