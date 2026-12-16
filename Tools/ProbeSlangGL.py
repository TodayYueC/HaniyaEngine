"""Test whether a project material plus the actual Vulkan wrapper emits portable GLSL 330."""
import argparse
import json
from pathlib import Path
import re
import subprocess
import tempfile


def probe(compiler, material):
    source = (Path(__file__).resolve().parents[1]/"Engine/Renderer/Shaders.hpp").read_text(encoding="utf8")
    parts = dict(re.findall(r'constexpr const char\* (\w+) = R"\((.*?)\)";', source, re.S))
    text = material.read_text(encoding="utf8")
    params = []
    if text.startswith("// params:"):
        params = [name.strip() for name in text.splitlines()[0][10:].split(",")]
    if len(params) > 4 or not all(re.fullmatch(r"[A-Za-z_]\w*", p) for p in params):
        raise ValueError("invalid shader parameters")
    wrapped = parts["lightTypes"] + parts["prelude"]
    wrapped += "".join(f"#define {p} s.material.{lane}\n" for p, lane in zip(params, "xyzw"))
    wrapped += f'#line 1 "{material.name}"\n{text}\n'
    wrapped += "".join(f"#undef {p}\n" for p in params)
    wrapped += parts["entries"]
    report = {}
    with tempfile.TemporaryDirectory() as folder:
        path = Path(folder)/"material.slang"
        path.write_text(wrapped, encoding="utf8")
        for entry in ("vertexMain", "fragmentMain"):
            output = path.with_suffix(".glsl")
            result = subprocess.run([compiler, path, "-entry", entry, "-target", "glsl", "-profile", "glsl_330",
                                     "-o", output], capture_output=True, timeout=60)
            diagnostics = result.stderr.decode("utf8", "replace").replace(str(path), path.name)
            if result.returncode:
                report[entry] = dict(emitted=False, diagnostic=diagnostics[:800])
                continue
            glsl = output.read_text(encoding="utf8")
            version = re.search(r"^#version (\d+)", glsl, re.M)
            report[entry] = dict(emitted=True, version=int(version[1]) if version else None,
                                 extensions=sorted(set(re.findall(r"^#extension\s+(\S+)", glsl, re.M))),
                                 storage_buffers=bool(re.search(r"\bbuffer\s+\w+\s*\{", glsl)),
                                 nonuniform="nonuniform" in glsl.lower())
    return report


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("compiler", type=Path)
    parser.add_argument("material", type=Path)
    args = parser.parse_args()
    print(json.dumps(probe(args.compiler.resolve(), args.material), indent=2))
