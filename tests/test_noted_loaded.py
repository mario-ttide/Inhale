"""The noted pipelines of the programs the shader preparation left in memory are built before the title too.

Under RX_VK_LOAD=create (the default where the GPU has mesh shaders) a start builds no pipeline before the title: a program's
noted pipelines are made when the game makes the program (gpu/vk/vk_programs.cpp load_at_create), for programs whose records
are in the program cache's list. A start that prepared the shaders (a first start, a new build, the cache dropped) has read or
translated the state lists' programs already, and their records are no longer in that list, so their create calls queued
nothing and every one of their pipelines was made at its first draw: 984 pipelines and 837 ms of waits in a 60-second walk,
200-400 ms stops at each new area, where a later start makes them all while the area loads (2026-12-16; the life log: 884 of
885 programs ready at their first draw, 456 needing a pipeline, 424 of them created 100 ms or more before it).
precompile_at_create (gpu/vk/vk_draw.cpp) gives those in memory to the pass that builds the noted pipelines of the programs it
holds, from the caches, as upstream does for the mesh fallback's programs (tests/test_fallback_loaded.py). Compile and run the
rule (gpu/vk/noted_loaded.h), and check the source uses it there. No game or GPU is needed.

python -I -B tests/test_noted_loaded.py [--cxx c++]
"""
import argparse
import os
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path
sys.path.insert(0, str(Path(__file__).resolve().parent))   # (tests/srccut.py: python -I leaves this folder off the path)
from srccut import block   # noqa: E402

RUN_ALL_ARGS = ["--cxx", "{cxx}"]

ROOT = Path(__file__).resolve().parents[1]


def check_source():
    draw = (ROOT / "gpu/vk/vk_draw.cpp").read_text(encoding="utf-8")
    problems = []
    if '#include "noted_loaded.h"' not in draw:
        return ["vk_draw.cpp does not include noted_loaded.h: a start that prepared the shaders builds its noted pipelines in play"]
    body = block(draw, "void precompile_at_create(void (*progress)(size_t done, size_t total)) {")
    call = body.find("noted_loaded::each(programs, ")
    if call < 0:
        return ["precompile_at_create does not give the noted programs in memory to its pass: their pipelines are built in play"]
    # (after the programs read in now went to the pass, so none is given twice; under the lock on the programs; before the notes
    # of what the pass holds are gathered and its workers start)
    read_in = body.find("program_cache_load_some(")
    if read_in < 0 or read_in > call:
        problems.append("precompile_at_create gives the programs in memory before those it reads in: a key may be given twice")
    lock = body.rfind("std::lock_guard lk(shader_mu);", 0, call)
    if lock < 0 or lock < read_in:
        problems.append("precompile_at_create walks the programs in memory without the lock on them")
    for later in ("pass->notes_of[r.prog].push_back(r);", "threads.emplace_back(worker);"):
        at = body.find(later)
        if at < 0 or at < call:
            problems.append("precompile_at_create reaches %r before it gives the programs in memory" % later)
    if "pass->kept.push_back(&p);" not in body[call:call + 400]:
        problems.append("the programs in memory are not put in the pass's kept list, whose noted pipelines its workers build")
    return problems


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--cxx", default=os.environ.get("CXX", "c++"))
    args = parser.parse_args()
    cxx = shutil.which(args.cxx)
    if not cxx:
        raise SystemExit("C++ compiler not found: " + args.cxx)
    problems = check_source()
    if not (ROOT / "gpu/vk/noted_loaded.h").exists():
        problems.append("gpu/vk/noted_loaded.h is missing")
    else:
        with tempfile.TemporaryDirectory(prefix="noted-loaded-") as tmp:
            exe = Path(tmp) / "noted-loaded"
            r = subprocess.run([cxx, "-std=c++20", "-Wall", "-Wextra", "-Werror", str(ROOT / "tests/noted_loaded_test.cpp"),
                                "-o", str(exe)], capture_output=True, text=True, timeout=120)
            if r.returncode:
                raise SystemExit("FAIL: noted_loaded_test.cpp does not compile\n" + r.stdout + r.stderr)
            r = subprocess.run([str(exe)], capture_output=True, text=True, timeout=120)
            print(r.stdout, end="")
            if r.returncode:
                problems.append("noted_loaded_test failed")
    if problems:
        raise SystemExit("FAIL:\n  " + "\n  ".join(problems))
    print("PASS: the noted programs in memory get their pipelines before the title")


if __name__ == "__main__":
    main()
