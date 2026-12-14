"""Run an isolated v1 startup probe. Emits JSON, not a frame-rate benchmark."""
import argparse
import json
import os
from pathlib import Path
import platform
import shutil
import subprocess
import sys
import tempfile
import time


def sample(binary, command, cwd):
    begin = time.perf_counter()
    with subprocess.Popen([binary,*command],cwd=cwd,stdout=subprocess.DEVNULL) as child:
        if os.name == "nt":
            import ctypes as c
            from ctypes import wintypes as w
            class Counters(c.Structure):
                _fields_ = [("size",w.DWORD),("faults",w.DWORD),("peak",c.c_size_t),
                            ("rest",c.c_size_t*7)]
            kernel = c.WinDLL("kernel32")
            kernel.OpenProcess.restype = w.HANDLE
            handle = kernel.OpenProcess(0x410,False,child.pid)
            peak = None
            try:
                child.wait(timeout=60)
                counters = Counters()
                counters.size = c.sizeof(counters)
                if handle and c.WinDLL("psapi").GetProcessMemoryInfo(
                        w.HANDLE(handle),c.byref(counters),counters.size):
                    peak = counters.peak
            finally:
                if handle:
                    kernel.CloseHandle(w.HANDLE(handle))
        else:
            _,status,usage = os.wait4(child.pid,0)
            child.returncode = os.waitstatus_to_exitcode(status)
            peak = usage.ru_maxrss * (1 if sys.platform=="darwin" else 1024)
        if child.returncode:
            raise RuntimeError(f"{binary.name} exited {child.returncode}")
    return {"elapsedMs":round((time.perf_counter()-begin)*1000,3),"peakResidentBytes":peak}


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("build",type=Path)
    parser.add_argument("--config",default="Release")
    parser.add_argument("--graphics",action="store_true")
    args = parser.parse_args()
    build = args.build.resolve()
    suffix = ".exe" if os.name=="nt" else ""
    folder = build if (build/("player"+suffix)).is_file() else build/args.config
    tools = {n:folder/(n+suffix) for n in ("player","haniya","assetpack")}
    report = {"platform":platform.platform(),"config":args.config,
              "binaries":{k:p.stat().st_size for k,p in tools.items()},
              "smoke":"skipped: no graphics requested"}
    with tempfile.TemporaryDirectory(dir=build) as tmp:
        path = Path(tmp)
        scene = path/"scene.json"
        scene.write_text('{"version":1,"revision":0,"entities":[]}',encoding="utf8")
        report["emptyInspect"] = [sample(tools["haniya"],["inspect",scene],path) for _ in range(3)]
        if args.graphics:
            binary = path/tools["player"].name
            shutil.copyfile(tools["player"],binary)
            binary.chmod(0o755)
            report["smoke"] = [sample(binary,["--smoke"],build) for _ in range(3)]
    print(json.dumps(report))


if __name__ == "__main__":
    main()
