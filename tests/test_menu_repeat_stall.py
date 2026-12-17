"""Game-free test: the Insert menu's held-arrow repeat (gpu/vk/vk_menu.cpp) does not count a stalled frame as time held.

The menu repeats an arrow or the D-pad held for 0.35 s. The D-pad's state is the game's last read of the pads
(host/nn_hid.c pad_raw_now), not the pad now. Changing the HDR row remakes the swapchain and the picture's output-sized
image, a frame of half a second and more: the first tick after it still saw the press that changed the row, held "for"
the stall, and repeated it. One press of Right went Native -> Off -> Expanded, or Expanded -> Native -> Off.

The repeat block is cut from vk_menu.cpp by its comment and run tick by tick with a fake clock and a fake pad:
- a tap of Right (100 ms), then a stall of 500 ms with the stale snapshot still saying Right, then the pad up: no repeat;
- Right held for 1 s at 60 ticks a second: the first repeat at 350 ms, then 12 a second (as before);
- Right held through a stall: no repeat until 350 ms of ticks after the stall.

    python -I -B tests/test_menu_repeat_stall.py --cxx clang++
"""
import argparse
import subprocess
import sys
import tempfile
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))   # (python -I leaves the check's own folder off the path)
from srccut import block   # noqa: E402

RUN_ALL_ARGS = ["--cxx", "{cxx}"]
ROOT = Path(__file__).resolve().parent.parent

HARNESS = r'''
#include <cstdint>
#include <cstdio>
#include <cstdlib>
enum { HOS_PAD_UP = 12, HOS_PAD_DOWN = 13, HOS_PAD_LEFT = 14, HOS_PAD_RIGHT = 15 };
static int64_t now_ns;
static int64_t prof_now() { return now_ns; }
struct Flag { bool v; bool load() const { return v; } };
static Flag open_now{true};
static int listening = 0;
static bool held[16];
/* one menu tick at time t (ms) with the pads' snapshot raw: whether Right was pressed by the repeat */
static bool tick(int64_t t_ms, uint32_t raw) {
    now_ns = t_ms * 1000000LL;
    bool press[16] = {};
    CUT
    return press[4];
}
static int fails;
static void expect(bool ok, const char* what) { if (!ok) { printf("FAIL: %s\n", what); fails++; } }
int main() {
    const uint32_t R = 1u << HOS_PAD_RIGHT;
    int64_t t = 0;
    /* a tap of 100 ms, then a 500 ms stall with the stale snapshot still down, then up */
    int repeats = 0;
    for (; t <= 96; t += 16) repeats += tick(t, R);
    repeats += tick(t + 500, R);   /* the first tick after the stall: the game has not read the pads since */
    t += 516;
    repeats += tick(t, 0);
    expect(repeats == 0, "a tap before a stalled frame repeated (a second step of the HDR row)");
    if (repeats) printf("  repeats after the tap and the stall: %d\n", repeats);
    /* held for 1 s at 60 ticks a second: first repeat at 350 ms */
    t += 1000;
    tick(t, 0);
    const int64_t start = t + 16;
    int64_t first = -1;
    repeats = 0;
    for (int64_t u = start; u <= start + 1000; u += 16) {
        if (tick(u, R)) { repeats++; if (first < 0) first = u - start; }
    }
    expect(first >= 350 && first < 370, "a held Right: the first repeat at 0.35 s");
    expect(repeats >= 6 && repeats <= 9, "a held Right: 12 repeats a second after the first");
    printf("held 1 s: first repeat at %lld ms, %d repeats\n", (long long)first, repeats);
    /* held through a stall: 200 ms held, a stall of 500 ms, held on: no repeat before 350 ms after the stall */
    tick(start + 3000, 0);
    const int64_t s2 = start + 3016;
    first = -1;
    for (int64_t u = s2; u <= s2 + 192; u += 16) if (tick(u, R) && first < 0) first = u - s2;
    const int64_t after = s2 + 192 + 500;
    for (int64_t u = after; u <= after + 600; u += 16) if (tick(u, R) && first < 0) first = u - s2;
    expect(first >= 692 + 350, "a Right held through a stall: the stall counted as held");
    printf("held through a stall: first repeat at %lld ms (the stall ends at 692)\n", (long long)first);
    if (fails) return 1;
    puts("ok");
    return 0;
}
'''


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--cxx", default="c++")
    args = parser.parse_args()
    src = (ROOT / "gpu/vk/vk_menu.cpp").read_text(encoding="utf-8")
    cut = block(src, "{   // holding an arrow or the D-pad repeats it")
    with tempfile.TemporaryDirectory() as tmp:
        test = Path(tmp) / "t.cpp"
        test.write_text(HARNESS.replace("CUT", cut), encoding="utf-8")
        exe = Path(tmp) / "t"
        subprocess.run([args.cxx, "-std=c++17", "-Wall", "-Werror", str(test), "-o", str(exe)], check=True)
        out = subprocess.run([str(exe)], capture_output=True, text=True)
        sys.stdout.write(out.stdout)
        assert out.returncode == 0 and out.stdout.rstrip().endswith("ok"), "test_menu_repeat_stall: failed"
    print("test_menu_repeat_stall: ok")


if __name__ == "__main__":
    main()
