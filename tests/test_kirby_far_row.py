"""Game-free test of host/kirby_far.c and the Graphics tab's Distant animation row (game/mods/kirby/mod.toml).

The host file's functions are cut from the source and compiled with a stand-in for HOS_SETTING_NOW:

  - the row's 0, 1 and 2 become kirby_far_reach at the next present, in play, each time it changes;
  - no answer from the settings snapshot: 1, the build's choice before the row; a value past 2: 1;
  - HOS_KIRBY_FAR=0, 1 or 2 stands over the row; any other value is no choice;
  - the level log: off unless HOS_KIRBY_FAR_LOG is set (then kirby_far_log_on is 1), and each level is counted, a level
    past 4 with the 4s; a change of the choice is said once, the default at the start is not.

And the source around it: the present calls it (kirby_fps_presented), game/mods/kirby/mod.toml declares kirby_far
(three choices, 1 by default, applies at once, lockedWhen HOS_KIRBY_FAR), game/settings_abi.h exposes kirby_far,
and host/kirby_sites.c reads kirby_far_reach.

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
static int mock_row = -1, asked;   /* (-1: snapshot not ready yet, gives back default) */
#define HOS_SETTING(field, def) (asked = 1, mock_row < 0 ? (def) : mock_row)

/* SOURCE */

int main(int argc, char **argv) {
    const char *c = argv[1];
    if (!strcmp(c, "row")) {
        kirby_far_presented();
        assert(asked == 1 && kirby_far_reach == 1 && logs == 0);   /* (the default at the start is not said) */
        const int seq[] = {0, 2, 2, 1, 7, 0};
        const int want[] = {0, 2, 2, 1, 1, 0};
        for (int i = 0; i < 6; i++) {
            mock_row = seq[i];
            kirby_far_presented();
            assert(kirby_far_reach == want[i]);
        }
        assert(logs == 4);   /* (0, 2, 1, 0: each change once) */
        assert(!kirby_far_log_on);
        kirby_far_level(1);   /* (counted whatever, called only with the log on) */
    } else if (!strcmp(c, "want")) {
        mock_row = 2;
        kirby_far_presented();
        printf("%d\n", kirby_far_reach);
    } else if (!strcmp(c, "log")) {
        kirby_far_presented();
        assert(kirby_far_log_on);
        for (int f = 0; f < 300; f++) {
            kirby_far_level(0), kirby_far_level(0), kirby_far_level(3), kirby_far_level(9);
            if (f < 298) kirby_far_presented();   /* (with the first, 299 presents) */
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

# (HOS_KIRBY_FAR's value, the reach with the row at 2)
WANT = ((None, 2), ("0", 0), ("1", 1), ("2", 2), ("3", 2), ("-1", 2), ("off", 2), ("", 2))


def check_source():
    fps = (ROOT / "host/kirby_fps.c").read_text(encoding="utf-8")
    assert "kirby_far_presented();" in block(fps, "void kirby_fps_presented(void) {"), \
        "kirby_fps_presented no longer calls kirby_far_presented"
    mod = (ROOT / "game/mods/kirby/mod.toml").read_text(encoding="utf-8")
    row = between(mod, 'id = "kirby_far"', '[[settings]]')
    assert 'label = "Distant animation"' in row and "default = 1" in row, row
    assert 'options = ["Game\'s", "Middle distance", "All distances"]' in row, row
    assert "restart = true" not in row and "presetExempt = true" in row and "Applies at once." in row, row
    assert 'when = "env.HOS_KIRBY_FAR"' in row, row
    abi = (ROOT / "game/settings_abi.h").read_text(encoding="utf-8")
    assert "int32_t kirby_far;" in abi and 'X(kirby_far, "kirby_far")' in abi
    sites = (ROOT / "host/kirby_sites.c").read_text(encoding="utf-8")
    assert "kirby_far_reach" in sites
    return (ROOT / "host/kirby_far.c").read_text(encoding="utf-8")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--cxx", default="c++")
    args = parser.parse_args()
    far = check_source()
    cut = "\n".join([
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
    print("test_kirby_far_row: ok")


if __name__ == "__main__":
    main()
