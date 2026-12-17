"""Game-free test of host/kirby_lod_model.c and the Graphics tab's Full detail models row (nx2/kirby_lod_model.py's hooks
read it).

The host file's functions are cut from the source and compiled with a stand-in for the renderer's option callback:

  - the row's 0 and 1 become kirby_lod_model_full at the next present, in play, each time it changes; no answer from
    the renderer (a menu not up yet) or a value past 1: 0, the game's;
  - HOS_KIRBY_LOD_MODEL=0 or 1 stands over the row; any other value is no choice;
  - the log: off unless HOS_KIRBY_LOD_MODEL_LOG is set (then kirby_lod_model_log_on is 1), each place's draws and coarse
    draws counted, said every 300 presents and counted afresh; a change of the choice is said once, the game's at the
    start is not.

And the source around it: the present calls it (kirby_fps_presented), the renderer answers option 1007 from the row,
the row is this game's (kirby_row), a toggle that applies in play, off by default, locked by the variable at 0 or 1
alone (locked_by, cut and compiled), and the ini key is known (tests/test_menu_ini_keys.py).

    python -I tests/test_kirby_lod_model_row.py --cxx clang++
"""
import argparse
import os
import subprocess
import sys
import tempfile
from pathlib import Path

RUN_ALL_ARGS = ["--cxx", "{cxx}"]

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(Path(__file__).resolve().parent))   # (python -I leaves the check's own folder off the path)
from srccut import between, block

FIXTURE = r'''
#include <assert.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "gpu/vk/compat/inhale_env.h"

static int logs;
void hos_log(const char *fmt, ...) { va_list ap; va_start(ap, fmt); vprintf(fmt, ap); va_end(ap); printf("\n"); logs++; }
static int row = -1, asked;   /* (-1: the renderer gives back what it was told otherwise) */
int rx_option(int id, int otherwise) { asked = id; return row < 0 ? otherwise : row; }

/* SOURCE */

int main(int argc, char **argv) {
    const char *c = argv[1];
    if (!strcmp(c, "row")) {
        kirby_lod_model_presented();
        assert(asked == 1007 && kirby_lod_model_full == 0 && logs == 0);   /* (the game's at the start is not said) */
        const int seq[] = {1, 1, 0, 2, 1, 0};
        const int want[] = {1, 1, 0, 0, 1, 0};
        for (int i = 0; i < 6; i++) {
            row = seq[i];
            kirby_lod_model_presented();
            assert(kirby_lod_model_full == want[i]);
        }
        assert(logs == 4);   /* (1, 0, 1, 0: each change once) */
        assert(!kirby_lod_model_log_on);
    } else if (!strcmp(c, "want")) {
        row = 1;
        kirby_lod_model_presented();
        printf("%d\n", kirby_lod_model_full);
    } else if (!strcmp(c, "log")) {
        kirby_lod_model_presented();
        assert(kirby_lod_model_log_on);
        for (int f = 0; f < 300; f++) {
            kirby_lod_model_level(0, 0), kirby_lod_model_level(0, 1), kirby_lod_model_level(1, 1);
            if (f < 298) kirby_lod_model_presented();   /* (with the first, 299 presents) */
        }
        const int before = logs;
        kirby_lod_model_presented();   /* (the 300th) */
        assert(logs == before + 1);
        for (int i = 0; i < 2; i++) assert(kirby_lod_model_draws[i] == 0 && kirby_lod_model_coarse[i] == 0);
    }
    printf("ok\n");
    return 0;
}
'''

LOCK_FIXTURE = r'''
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include "gpu/vk/compat/inhale_env.h"
namespace {
/* SOURCE */
}
int main(int, char **argv) { const char *s = locked_by(argv[1]); std::printf("%s\n", s ? "locked" : "free"); }
'''

# (HOS_KIRBY_LOD_MODEL's value, the choice with the row at 1)
WANT = ((None, 1), ("0", 0), ("1", 1), ("2", 1), ("-1", 1), ("off", 1), ("", 1))


def check_source():
    fps = (ROOT / "host/kirby_fps.c").read_text(encoding="utf-8")
    assert "kirby_lod_model_presented();" in block(fps, "void kirby_fps_presented(void) {"), \
        "kirby_fps_presented no longer calls kirby_lod_model_presented"
    api = (ROOT / "gpu/vk/vk_api.h").read_text(encoding="utf-8")
    assert "enum { HOS_OPT_KIRBY_FULL_LOD = 1007 };" in api
    replay = (ROOT / "gpu/vk/vk_replay.cpp").read_text(encoding="utf-8")
    assert "if (id == HOS_OPT_KIRBY_FULL_LOD) return opts.kirby_full_lod;" in replay, \
        "the renderer no longer answers the option"
    rows = (ROOT / "gpu/vk/menu/kirby_env_rows.cpp").read_text(encoding="utf-8")
    row = between(rows, '.key = "kirby_full_detail_models",', "menu::after(")
    assert ".value = &opts.kirby_full_lod," in row and ".lo = 0, .hi = 1," in row, row
    assert ".kind = menu::Kind::Toggle," in row, row
    assert ".restart" not in row and ".preset_exempt = true," in row and "Applies at once." in row, row
    assert 'locked_by("HOS_KIRBY_LOD_MODEL")' in row, row
    assert "int kirby_full_lod = 0;" in (ROOT / "gpu/vk/vk_menu.h").read_text(encoding="utf-8"), \
        "Full detail models starts off, the game's"
    menu = (ROOT / "gpu/vk/vk_menu.cpp").read_text(encoding="utf-8")
    assert "r.value == &opts.kirby_full_lod" in block(menu, "bool kirby_row(const Row& r) {"), \
        "kirby_row: the Full detail models row must hide while the other game runs"
    keys = (ROOT / "tests/test_menu_ini_keys.py").read_text(encoding="utf-8")
    assert '"kirby_full_detail_models": "&opts.kirby_full_lod",' in keys
    return (ROOT / "host/kirby_lod_model.c").read_text(encoding="utf-8"), rows


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--cxx", default="c++")
    args = parser.parse_args()
    src, rows = check_source()
    cut = "\n".join([
        "enum { HOS_OPT_KIRBY_FULL_LOD = 1007 };",
        between(src, "int kirby_lod_model_full;", "\n"),
        between(src, "int kirby_lod_model_log_on;", "\n"),
        between(src, "static unsigned long long kirby_lod_model_draws[2], kirby_lod_model_coarse[2];", "\n"),
        block(src, "void kirby_lod_model_level(int site, uint32_t mesh) {"),
        block(src, "int kirby_lod_model_want(void) {"),
        block(src, "void kirby_lod_model_presented(void) {"),
    ])
    clean = {k: v for k, v in os.environ.items() if k not in ("HOS_KIRBY_LOD_MODEL", "HOS_KIRBY_LOD_MODEL_LOG")}
    with tempfile.TemporaryDirectory() as tmp:
        test = Path(tmp) / "test.c"
        test.write_text(FIXTURE.replace("/* SOURCE */", cut), encoding="utf-8")
        exe = Path(tmp) / "test"
        subprocess.run([args.cxx, "-std=c11", "-Wall", "-Werror", "-I", str(ROOT), "-x", "c", str(test), "-o", str(exe)],
                       check=True)
        out = subprocess.run([str(exe), "row"], capture_output=True, text=True, env=clean)
        assert out.returncode == 0 and out.stdout.rstrip().endswith("ok"), ("row", out.stdout, out.stderr)
        out = subprocess.run([str(exe), "log"], capture_output=True, text=True,
                             env=dict(clean, HOS_KIRBY_LOD_MODEL_LOG="1"))
        assert out.returncode == 0 and out.stdout.rstrip().endswith("ok"), ("log", out.stdout, out.stderr)
        assert "shape draws 2.0 (the game's coarse 1.0), instanced 1.0 (coarse 1.0)" in out.stdout, out.stdout
        for value, chosen in WANT:
            env = dict(clean) if value is None else dict(clean, HOS_KIRBY_LOD_MODEL=value)
            out = subprocess.run([str(exe), "want"], capture_output=True, text=True, env=env)
            assert out.returncode == 0 and out.stdout.split("\n")[-3:-1] == [str(chosen), "ok"], (value, out.stdout)
        lock = block(rows, "const char* locked_by(const char* name) {")
        caps = between(rows, "constexpr int kFpsCaps[]", "\n") if "constexpr int kFpsCaps[]" in rows else ""
        test = Path(tmp) / "lock.cpp"
        test.write_text(LOCK_FIXTURE.replace("/* SOURCE */", caps + "\n" + lock), encoding="utf-8")
        exe = Path(tmp) / "lock"
        subprocess.run([args.cxx, "-std=c++20", "-Wall", "-Werror", "-Wno-unused-const-variable", "-I", str(ROOT),
                        str(test), "-o", str(exe)], check=True)
        for value, state in ((None, "free"), ("0", "locked"), ("1", "locked"), ("2", "free"), ("x", "free")):
            env = dict(clean) if value is None else dict(clean, HOS_KIRBY_LOD_MODEL=value)
            out = subprocess.run([str(exe), "HOS_KIRBY_LOD_MODEL"], capture_output=True, text=True, env=env)
            assert out.stdout.strip() == state, (value, out.stdout, out.stderr)
    print("test_kirby_lod_model_row: ok")


if __name__ == "__main__":
    main()
