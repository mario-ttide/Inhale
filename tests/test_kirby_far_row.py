"""Game-free test of host/kirby_far.c and the Graphics tab's Distant animation row (nx2/kirby_far.py's hooks read it).

The host file's functions are cut from the source and compiled with a stand-in for the renderer's option callback:

  - the row's 0, 1 and 2 become kirby_far_reach at the next present, in play, each time it changes;
  - no answer from the renderer (a menu not up yet): 1, the build's choice before the row; a value past 2: 1;
  - HOS_KIRBY_FAR=0, 1 or 2 stands over the row; any other value is no choice;
  - the level log: off unless HOS_KIRBY_FAR_LOG is set (then kirby_far_log_on is 1), and each level is counted, a level
    past 4 with the 4s; a change of the choice is said once, the default at the start is not.

And the source around it: the present calls it (kirby_fps_presented), the renderer answers option 1004 from the row,
the row is this game's (kirby_row), applies in play, three choices, 1 by default, locked by the variable at 0, 1 or 2
alone (locked_by, cut and compiled), and the ini key is known (tests/test_menu_ini_keys.py).

    python -I tests/test_kirby_far_row.py --cxx clang++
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
        kirby_far_presented();
        assert(asked == 1004 && kirby_far_reach == 1 && logs == 0);   /* (the default at the start is not said) */
        const int seq[] = {0, 2, 2, 1, 7, 0};
        const int want[] = {0, 2, 2, 1, 1, 0};
        for (int i = 0; i < 6; i++) {
            row = seq[i];
            kirby_far_presented();
            assert(kirby_far_reach == want[i]);
        }
        assert(logs == 4);   /* (0, 2, 1, 0: each change once) */
        assert(!kirby_far_log_on);
        kirby_far_level(1);   /* (counted whatever, called only with the log on) */
    } else if (!strcmp(c, "want")) {
        row = 2;
        kirby_far_presented();
        printf("%d\n", kirby_far_reach);
    } else if (!strcmp(c, "log")) {
        kirby_far_presented();
        assert(kirby_far_log_on);
        for (int f = 0; f < 300; f++) {
            kirby_far_level(0), kirby_far_level(0), kirby_far_level(3), kirby_far_level(9);
            if (f < 298) kirby_far_presented();   /* (with the first, 299 presents)  */
        }
        const int before = logs;
        kirby_far_presented();   /* (the 300th) */
        assert(logs == before + 1);
        for (int i = 0; i < 5; i++) assert(kirby_far_levels[i] == 0);   /* (counted afresh) */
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

# (HOS_KIRBY_FAR's value, the reach with the row at 2)
WANT = ((None, 2), ("0", 0), ("1", 1), ("2", 2), ("3", 2), ("-1", 2), ("off", 2), ("", 2))


def check_source():
    fps = (ROOT / "host/kirby_fps.c").read_text(encoding="utf-8")
    assert "kirby_far_presented();" in block(fps, "void kirby_fps_presented(void) {"), \
        "kirby_fps_presented no longer calls kirby_far_presented"
    api = (ROOT / "gpu/vk/vk_api.h").read_text(encoding="utf-8")
    assert "enum { HOS_OPT_KIRBY_FAR = 1004 };" in api
    replay = (ROOT / "gpu/vk/vk_replay.cpp").read_text(encoding="utf-8")
    assert "if (id == HOS_OPT_KIRBY_FAR) return opts.kirby_far;" in replay, "the renderer no longer answers the option"
    rows = (ROOT / "gpu/vk/menu/kirby_env_rows.cpp").read_text(encoding="utf-8")
    row = between(rows, '.key = "kirby_distant_animation",', 'menu::after("kirby_keep_speed")')
    assert ".value = &opts.kirby_far," in row and ".lo = 0, .hi = 2," in row, row
    assert '.choices = {"The game\'s", "Middle distance", "All distances"},' in row, row
    assert ".restart" not in row and ".preset_exempt = true," in row and "Applies at once." in row, row
    assert 'locked_by("HOS_KIRBY_FAR")' in row, row
    assert "int kirby_far = 1;" in (ROOT / "gpu/vk/vk_menu.h").read_text(encoding="utf-8"), \
        "Distant animation starts at Middle distance, what the build did before the row"
    menu = (ROOT / "gpu/vk/vk_menu.cpp").read_text(encoding="utf-8")
    assert "r.value == &opts.kirby_far" in block(menu, "bool kirby_row(const Row& r) {"), \
        "kirby_row: the Distant animation row must hide while the other game runs"
    keys = (ROOT / "tests/test_menu_ini_keys.py").read_text(encoding="utf-8")
    assert '"kirby_distant_animation": "&opts.kirby_far",' in keys
    return (ROOT / "host/kirby_far.c").read_text(encoding="utf-8"), rows


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--cxx", default="c++")
    args = parser.parse_args()
    far, rows = check_source()
    cut = "\n".join([
        "enum { HOS_OPT_KIRBY_FAR = 1004 };",
        between(far, "int kirby_far_reach = 1;", "\n"),
        between(far, "int kirby_far_log_on;", "\n"),
        between(far, "static unsigned long long kirby_far_levels[5];", "\n"),
        block(far, "void kirby_far_level(uint32_t level) {"),
        block(far, "int kirby_far_want(void) {"),
        block(far, "void kirby_far_presented(void) {"),
    ])
    clean = {k: v for k, v in os.environ.items() if k not in ("HOS_KIRBY_FAR", "HOS_KIRBY_FAR_LOG")}
    with tempfile.TemporaryDirectory() as tmp:
        test = Path(tmp) / "test.c"
        test.write_text(FIXTURE.replace("/* SOURCE */", cut), encoding="utf-8")
        exe = Path(tmp) / "test"
        subprocess.run([args.cxx, "-std=c11", "-Wall", "-Werror", "-I", str(ROOT), "-x", "c", str(test), "-o", str(exe)],
                       check=True)
        out = subprocess.run([str(exe), "row"], capture_output=True, text=True, env=clean)
        assert out.returncode == 0 and out.stdout.rstrip().endswith("ok"), ("row", out.stdout, out.stderr)
        out = subprocess.run([str(exe), "log"], capture_output=True, text=True, env=dict(clean, HOS_KIRBY_FAR_LOG="1"))
        assert out.returncode == 0 and out.stdout.rstrip().endswith("ok"), ("log", out.stdout, out.stderr)
        assert "objects a frame at level 0 2.0, 1 0.0, 2 0.0, 3 1.0, 4 1.0" in out.stdout, out.stdout
        for value, chosen in WANT:
            env = dict(clean) if value is None else dict(clean, HOS_KIRBY_FAR=value)
            out = subprocess.run([str(exe), "want"], capture_output=True, text=True, env=env)
            assert out.returncode == 0 and out.stdout.split("\n")[-3:-1] == [str(chosen), "ok"], (value, out.stdout)
        test = Path(tmp) / "lock.cpp"
        test.write_text(LOCK_FIXTURE.replace("/* SOURCE */", block(rows, "const char* locked_by(const char* name) {")),
                        encoding="utf-8")
        exe = Path(tmp) / "lock"
        subprocess.run([args.cxx, "-std=c++20", "-Wall", "-Werror", "-I", str(ROOT), str(test), "-o", str(exe)], check=True)
        for value, state in ((None, "free"), ("0", "locked"), ("2", "locked"), ("3", "free"), ("x", "free")):
            env = dict(clean) if value is None else dict(clean, HOS_KIRBY_FAR=value)
            out = subprocess.run([str(exe), "HOS_KIRBY_FAR"], capture_output=True, text=True, env=env)
            assert out.stdout.strip() == state, (value, out.stdout, out.stderr)
    print("test_kirby_far_row: ok")


if __name__ == "__main__":
    main()
