"""Game-free test of the Graphics tab's Expanded pipeline guesser row (gpu/vk/kirby_guess.h, docs/design.md "2026-12-16:
the expanded pipeline guesser").

Compiled from the sources:

  - kirby_guess.h: the row makes Compile shaders All only when RX_VK_COMPILE_SHADERS is not set and the build's
    compile_shaders= is not 1 already; a start runs the prediction on All, not at an update's start, when the programs
    were prepared now, a prediction was left unfinished, or none has finished (the row just turned on in a prepared
    folder: the case upstream's start skipped);
  - the row's lock (guess_locked, cut from gpu/vk/menu/kirby_env_rows.cpp, the game folder a stand-in): the variable
    locks it, and so does compile_shaders=1 in the game folder's inhale_options.ini; 0, another key or no file do not.

And the source around them: compile_level_all asks the row under the variable and the build's line, both start paths
in vk_main.cpp use predict_at_start, the row (its key, a toggle off by default, after a restart, the help's warning that
the step takes substantially longer and will not eliminate every stutter), kirby_row, and the ini key.

    python -I tests/test_kirby_guess_row.py --cxx clang++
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

RULES = r'''
#include <cassert>
#include <cstdio>
#include "gpu/vk/kirby_guess.h"
int main() {
    using namespace kirby_guess;
    // (env_set, build_all, row): only the row alone turns it on
    assert(row_turns_on(false, false, 1));
    assert(!row_turns_on(false, false, 0));
    assert(!row_turns_on(true, false, 1));    // (RX_VK_COMPILE_SHADERS decides alone: "most" stays Most)
    assert(!row_turns_on(false, true, 1));    // (the build's All is All already)
    // (all, update, prepared, pending, complete)
    assert(predict_at_start(true, false, false, false, false));   // (a prepared folder, the row just on: the new case)
    assert(predict_at_start(true, false, true, false, true));     // (the programs prepared now: as upstream)
    assert(predict_at_start(true, false, false, true, true));     // (one left unfinished: as upstream)
    assert(!predict_at_start(true, false, false, false, true));    // (done once: not again at every start)
    assert(!predict_at_start(false, false, true, true, false));    // (Most: never)
    assert(!predict_at_start(true, true, false, true, false));     // (an update's start: never)
    std::printf("ok\n");
}
'''

LOCK_FIXTURE = r'''
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
namespace {
std::filesystem::path game_dir_path() { return std::filesystem::path(std::getenv("GAME_DIR")); }
/* SOURCE */
}
int main() { const char* s = guess_locked(); std::printf("%s\n", s ? s : "free"); }
'''

# (RX_VK_COMPILE_SHADERS, the game folder's inhale_options.ini or None, what the row shows)
LOCKS = ((None, None, "free"), (None, "compile_shaders=0\n", "free"), (None, "compile_shaders=1\n", "On already"),
         (None, "output_res=3840x2160\ncompile_shaders=1\n", "On already"), (None, "compile_shaders=2\n", "free"),
         (None, "output_res=3840x2160\n", "free"), ("all", None, "Set by RX_VK_COMPILE_SHADERS"),
         ("most", "compile_shaders=1\n", "Set by RX_VK_COMPILE_SHADERS"))

HELP_MUST = ("substantially increases how long the shader precompilation step takes",
             "It should reduce the stutters the standard step leaves, but it will not eliminate all of them.",
             "Applies at the next start.")


def check_source():
    draw = (ROOT / "gpu/vk/vk_draw.cpp").read_text(encoding="utf-8")
    level = block(draw, "bool compile_level_all() {")
    turn = 'kirby_guess::row_turns_on(getenv("RX_VK_COMPILE_SHADERS") != nullptr, v == 1, opts.kirby_guess)'
    assert turn in level, "compile_level_all no longer asks the row under the variable and the build's line"
    assert level.index(turn) < level.index("if (v) {"), "the row must be asked before All is decided and said"
    main = (ROOT / "gpu/vk/vk_main.cpp").read_text(encoding="utf-8")
    rule = "kirby_guess::predict_at_start(compile_all(), update, prepared, predict_pending(), predicted_complete())"
    screen = block(main, "void prepare_with_screen() {")
    assert rule in screen, "the start with its screen no longer runs the prediction where none has finished"
    assert main.count(rule) == 2, "both start paths (the screen's, the console's) must run it alike"
    assert "(prepared || (!update && predict_pending())) && compile_all()" not in main, "upstream's old rule is back"
    rows = (ROOT / "gpu/vk/menu/kirby_env_rows.cpp").read_text(encoding="utf-8")
    row = between(rows, '.key = "kirby_pipeline_guesser",', 'menu::after("kirby_distant_animation")')
    assert '.label = "Expanded pipeline guesser",' in row, row
    assert ".kind = menu::Kind::Toggle," in row and ".value = &opts.kirby_guess," in row, row
    assert ".restart = true," in row and ".locked = guess_locked}" in row, row
    help_text = "".join(part.split('"')[1] for part in between(row, ".help = ", ".kind").split("\n") if '"' in part)
    for want in HELP_MUST:
        assert want in help_text, ("the row's help must say", want)
    assert "int kirby_guess = 0;" in (ROOT / "gpu/vk/vk_menu.h").read_text(encoding="utf-8"), "off by default"
    menu = (ROOT / "gpu/vk/vk_menu.cpp").read_text(encoding="utf-8")
    assert "r.value == &opts.kirby_guess" in block(menu, "bool kirby_row(const Row& r) {"), \
        "kirby_row: the row must hide while the other game runs"
    keys = (ROOT / "tests/test_menu_ini_keys.py").read_text(encoding="utf-8")
    assert '"kirby_pipeline_guesser": "&opts.kirby_guess",' in keys
    return rows


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--cxx", default="c++")
    args = parser.parse_args()
    rows = check_source()
    clean = {k: v for k, v in os.environ.items() if k != "RX_VK_COMPILE_SHADERS"}
    with tempfile.TemporaryDirectory() as tmp:
        test = Path(tmp) / "rules.cpp"
        test.write_text(RULES, encoding="utf-8")
        exe = Path(tmp) / "rules"
        subprocess.run([args.cxx, "-std=c++20", "-Wall", "-Werror", "-I", str(ROOT), str(test), "-o", str(exe)], check=True)
        out = subprocess.run([str(exe)], capture_output=True, text=True)
        assert out.returncode == 0 and out.stdout.strip() == "ok", ("rules", out.stdout, out.stderr)
        test = Path(tmp) / "lock.cpp"
        test.write_text(LOCK_FIXTURE.replace("/* SOURCE */", block(rows, "const char* guess_locked() {")), encoding="utf-8")
        exe = Path(tmp) / "lock"
        subprocess.run([args.cxx, "-std=c++20", "-Wall", "-Werror", "-I", str(ROOT), str(test), "-o", str(exe)], check=True)
        game = Path(tmp) / "game"
        game.mkdir()
        ini = game / "inhale_options.ini"
        for value, text, shown in LOCKS:
            if text is None:
                ini.unlink(missing_ok=True)
            else:
                ini.write_text(text, encoding="utf-8")
            env = dict(clean, GAME_DIR=str(game))
            if value is not None:
                env["RX_VK_COMPILE_SHADERS"] = value
            out = subprocess.run([str(exe)], capture_output=True, text=True, env=env)
            assert out.returncode == 0 and out.stdout.startswith(shown), (value, text, out.stdout, out.stderr)
    print("test_kirby_guess_row: ok")


if __name__ == "__main__":
    main()
