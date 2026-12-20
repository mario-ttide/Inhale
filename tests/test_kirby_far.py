"""Far animated objects at the frame rate (game/mods/kirby/sites.toml, host/kirby_sites.c), game-free.

The game sorts each animated object into an update level by its distance to the camera (f_80901dc0: level 1 every
second frame, level 2 one in four). Three branches change, as v3's nx2/kirby_far.py changed their words before the builder
moved to Rust (docs/design.md, "far objects at 30 and 15 updates a second"):

  main+0x8e21a0  b.mi  (past step 1, no step 2: level 1)   never taken   (an allow site whose callback answers 0)
  main+0x8e21f4  b.pl  (not past step 1: near)             always taken  (a branch site whose callback answers 1)
  main+0x8e2180  b.pl  (not past step 2: on to step 1)     always taken  (a branch site whose callback answers 1)

Checked: each site is in the kirby mod's table at that instruction of build 395fc326, with that form, on a worker
thread; the table's words match the game's branch there (its condition and register fields; the target is masked); its
row's engine names the callback of host/kirby_sites.c that game-core installs for it (kirby.rs), which answers so,
compiled and called; and the shared table, which the other game's build reads, has none of them. That the rows' outcome
sites are the host's is builder/crates/sites/tests/kirby_repository.rs.

    python -I -B tests/test_kirby_far.py [--cc gcc]
"""
import argparse
import subprocess
import sys
import tempfile
from pathlib import Path

RUN_ALL_ARGS = ["--cc", "gcc"]

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(Path(__file__).resolve().parent))   # (python -I leaves the check's own folder off the path)
from srccut import block  # noqa: E402
import kirby_sites_table as table  # noqa: E402

MAIN = 0x80020000   # (main's base in the lift's image: a table's f_<address> is main + the offset)
# (site, offset in main, the game's word there, the form, the answer)
FAR = (("kirby.farStepOne", 0x8e21a0, 0x54fffa64, "allow", 0),      # b.mi #0x8e20ec
       ("kirby.farNotPastOne", 0x8e21f4, 0x540001a5, "branch", 1),  # b.pl #0x8e2228
       ("kirby.farNotPastTwo", 0x8e2180, 0x54000305, "branch", 1))  # b.pl #0x8e21e0


def word_matches(signature, word):
    """The signature's first word (value/mask, ? nibbles) against the game's word"""
    first = signature.split()[0]
    value, _, mask = first.partition("/")
    if not mask:
        mask = "".join("0" if c == "?" else "f" for c in value)
        value = value.replace("?", "0")
    return word & int(mask, 16) == int(value, 16) & int(mask, 16)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--cc", default="gcc")
    args = parser.parse_args()
    bad = []
    rows, engine = table.rows(), table.installed()
    shared = table.SHARED.read_text(encoding="utf-8")
    sites_c = table.SITES_C.read_text(encoding="utf-8")
    calls = []
    for site, off, word, form, answer in FAR:
        d, loc = rows.get(site, ({}, {}))
        if d.get("at") != form or d.get("thread") != "worker":
            bad.append("%s: not a worker thread's %s site in the build's table" % (site, form))
        at = table.main_offset(loc, MAIN)
        if at != off:
            bad.append("%s: at main+%s, expected main+%#x" % (site, "%#x" % at if at is not None else "nowhere", off))
        # (a site with its own signature there: it must fit the game's branch; one `within` another's borrows it)
        if "signature" in loc and loc.get("signature_offset") == loc.get("offset") and not word_matches(loc["signature"], word):
            bad.append("%s: the signature does not fit the game's word %08x" % (site, word))
        if '"%s"' % site in shared:
            bad.append("%s: in the shared table, which the other game's build reads" % site)
        if not engine.get(site) or d.get("engine") != engine[site]:
            bad.append("%s: its row's engine %r is not the callback game-core installs (%r)" % (site, d.get("engine"), engine.get(site)))
            continue
        calls.append((site, engine[site], answer))
    if bad:
        raise SystemExit("FAIL:\n  " + "\n  ".join(bad))
    fixture = ["#include <stdint.h>", "#include <stdio.h>", "typedef struct { uint64_t x[32]; } Ctx;", "#define A64_NOESC"]
    fixture += sorted({block(sites_c, "int %s(Ctx *A64_NOESC c)" % fn) for _, fn, _ in calls})
    fixture.append("int main(void) { Ctx c = {{0}}; %s return 0; }" % " ".join(
        'printf("%%d\\n", %s(&c));' % fn for _, fn, _ in calls))
    with tempfile.TemporaryDirectory(prefix="kirby-far-") as tmp:
        src, exe = Path(tmp) / "far.c", Path(tmp) / "far.exe"
        src.write_text('int kirby_far_reach = 1;\n' + "\n".join(fixture) + "\n", encoding="utf-8")
        subprocess.run([args.cc, "-std=c11", "-Wall", "-Werror", str(src), "-o", str(exe)], check=True)
        got = subprocess.run([str(exe)], capture_output=True, text=True, check=True).stdout.split()
    for (site, fn, answer), g in zip(calls, got):
        if g != str(answer):
            bad.append("%s: %s answers %s, expected %d" % (site, fn, g, answer))
    if bad:
        raise SystemExit("FAIL:\n  " + "\n  ".join(bad))
    print("PASS: the three distance branches in the build's table at their instructions, as the game's words there;"
          " the allow answered 0, the two branches 1, each the callback installed; none in the shared table")


if __name__ == "__main__":
    main()
