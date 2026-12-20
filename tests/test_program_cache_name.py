"""Two shader stores on one game folder keep a program cache each (gpu/vk/program_cache_name.h, vk_progcache.cpp disk_init).

The program cache's head names the shader store its records are in, and a run of another store started the whole file over.
A program started from a packaged app (the Claude desktop app, MSIX) sees a %LOCALAPPDATA% of that app's own, so its runs had
another store, and each one emptied the player's inhale_programs.bin: their next session found "its programs are in another
shader store ... prepared again", 0 program keys kept, and built about a thousand pipelines in play, 200-400 ms stops at every
new area (2026-12-16, five sessions in a row). This builds and runs tests/program_cache_name_test.cpp (the name each store
gets, and two stores taking turns: each keeps its records), and checks that disk_init picks its file by that rule after the
store is open, before the file and its index are read.
python -I -B tests/test_program_cache_name.py [--cxx c++]
"""
import argparse
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
sys.path.insert(0, str(Path(__file__).resolve().parent))   # (tests/srccut.py: python -I leaves this folder off the path)
from srccut import block   # noqa: E402

RUN_ALL_ARGS = ["--cxx", "{cxx}"]

ROOT = Path(__file__).resolve().parents[1]


def check_sources():
    src = (ROOT / "gpu" / "vk" / "vk_progcache.cpp").read_text(encoding="utf-8")
    problems = []
    if '#include "program_cache_name.h"' not in src:
        return ["vk_progcache.cpp does not include program_cache_name.h: another store's run empties the player's cache"]
    init = block(src, "void disk_init() {")
    pick = init.find("program_cache_name::pick(")
    if pick < 0:
        return ["disk_init does not pick its file by program_cache_name::pick: another store's run empties the player's cache"]
    opened = init.find("store.open(") if "store.open(" in init else init.find("store->open(")
    if opened < 0 or opened > pick:
        problems.append("disk_init picks its file before the shader store is open: it does not know its store yet")
    for later in ("const std::string idx_path", "fopen(path.c_str(), \"rb\")"):
        at = init.find(later)
        if at < 0 or at < pick:
            problems.append("disk_init reads %r before it picks its file" % later)
    if "disk_path = path;" not in init:
        problems.append("disk_init does not keep the file it picked as disk_path")
    return problems


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--cxx", default=os.environ.get("CXX", "c++"))
    args = parser.parse_args()
    cxx = shutil.which(args.cxx)
    if not cxx:
        raise SystemExit("C++ compiler not found: " + args.cxx)
    problems = check_sources()
    if not (ROOT / "gpu" / "vk" / "program_cache_name.h").exists():
        problems.append("gpu/vk/program_cache_name.h is missing")
    else:
        with tempfile.TemporaryDirectory(prefix="inhale-program-cache-name-") as folder:
            exe = Path(folder) / "t"
            r = subprocess.run([cxx, "-std=c++17", "-O0", "-Wall", "-Wextra", "-Werror",
                                str(ROOT / "tests" / "program_cache_name_test.cpp"), "-o", str(exe)],
                               capture_output=True, text=True, timeout=120)
            if r.returncode:
                raise SystemExit("FAIL: program_cache_name_test.cpp does not compile\n" + r.stdout + r.stderr)
            files = Path(folder) / "cache"
            files.mkdir()
            r = subprocess.run([str(exe), str(files)], capture_output=True, text=True, timeout=60)
            print(r.stdout, end="")
            if r.returncode:
                problems.append("program_cache_name_test failed")
    if problems:
        raise SystemExit("FAIL:\n  " + "\n  ".join(problems))
    print("PASS: two shader stores on one game folder keep a program cache each")


if __name__ == "__main__":
    main()
