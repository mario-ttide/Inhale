"""Far animated objects at the frame rate, not at half or a quarter of it (Kirby and the Forgotten Land, Switch 2 Edition).

Every frame the game sorts each animated object into an update level by its squared distance to the camera
(main+0x8e2064 and on; the object's +0x84, +0x88 and +0x8c hold three distance steps, cumulative). Level 0 updates
every frame, level 1 only every second one (the dispatch at main+0x8e2350 tests the low bit of the frame counter plus the
object's index), level 2 one frame in four, level 3 sets a flag at +2 of the object's controller (its +0x19a7). Past the
first step an object is level 1 (level 2 when its bounding sphere is outside the view), past the second step level 2,
past the third level 3. At 60 presents a second, scenery past the first step moves at 30 and past the second at 15: in
the first stage's village the Maxim tomato sign and the Waddle Dees around it update every fourth present (measured with
a shot of each present, 59 pairs: a change every fourth pair), and every present with the levels switched off.

The Switch 1 game's 60 fps patch skips the first step: its edit at main+0x7f0d1c there turns the far test's conditional
branch into an unconditional one, so such an object is judged as if it were near. That alone leaves the tomato at one
update in four here, so this build skips the second step too (since 2026-11-17). The Switch 2 build's own patch
("60fps - Full", 1.1.0) turns the third step's b.pl at main+0x8e215c into a b, which skips the third step: past it the
animation stands still otherwise (level 3).

Which steps are skipped is the player's choice in play (the Graphics tab's Distant animation row, host/kirby_far.c), so
the words stay the game's and C after each of the four distance compares reads host/kirby_far.c's kirby_far_reach: at or
past the compare's reach it clears N, which is the game's own answer "not past this step" for the branch after it (b.pl
taken, b.mi not taken). The first step's compare is written twice (the compiler repeats it for an object with and
without a second step):

  main+0x8e2158  fcmp (the three steps)       then b.pl 0x8e2168 (not past: on to step 2)  reach 2: never past
  main+0x8e217c  fcmp (the first two steps)   then b.pl 0x8e21e0 (not past: on to step 1)  reach 1: never past
  main+0x8e219c  fcmp (the first step)        then b.mi 0x8e20ec (past: level 1)           reach 1: never past
  main+0x8e21f0  fcmp (the first step)        then b.pl 0x8e2228 (not past: near)          reach 1: never past

Reach 1 is what the build's three word edits did (b.mi to nop, the two b.pl to b), and the default; reach 0 the game's.
An object outside the view keeps its level 2 (or 1) at every reach: the visibility test the near path ends with is not
changed. The Switch 1 patch's other two edits (0x5330d8, 0x533110) force the main loop's wait to one vertical sync, which
is the frame pacing. That already runs at 60 here, so they are not carried over.

C after the dispatch's store of the level (main+0x8e2314, str w24, [x26, #0x90]) counts the levels while
HOS_KIRBY_FAR_LOG=1 (kirby_far_log_on), and costs a load and a compare otherwise.

The hooks are C after the instructions (lifter.after), so the function keeps the guest context (nx2/guest_locals.py
keep_spliced); the image the guest reads stays the game's. Each site's word is checked: another build leaves them out,
and says so.
"""

BUILD_ID = "395fc326c2e5b1651d937074f8cfd75de63184d9"
FCMP_S4_S3 = 0x1e232080   # fcmp s4, s3: the steps' square against the distance's square
# (offset in main, the game's word, the reach from which the compare is never past)
COMPARES = (
    (0x8e2158, FCMP_S4_S3, 2),
    (0x8e217c, FCMP_S4_S3, 1),
    (0x8e219c, FCMP_S4_S3, 1),
    (0x8e21f0, FCMP_S4_S3, 1),
)
LEVEL_STORE = (0x8e2314, 0xb9009358)   # str w24, [x26, #0x90]: the object's update level


def compare_text(reach):
    return ("{ extern int kirby_far_reach; if (kirby_far_reach >= %d) c->n = 0; }"
            "   /* (nx2/kirby_far.py: this distance step skipped at Distant animation %d and up) */" % (reach, reach))


LEVEL_TEXT = ("{ extern int kirby_far_log_on; extern void kirby_far_level(uint32_t); "
              "if (kirby_far_log_on) kirby_far_level((uint32_t)c->x[24]); }"
              "   /* (nx2/kirby_far.py: the levels counted for HOS_KIRBY_FAR_LOG) */")


def sites():
    """[(offset in main, the game's word, the C after it)]"""
    return [(off, old, compare_text(reach)) for off, old, reach in COMPARES] + [LEVEL_STORE + (LEVEL_TEXT,)]


def install(lifter, img, main_base, build_id):
    """The hooks into lifter.after; returns how many (0 when this is another build or code)"""
    all_sites = sites()
    if build_id != BUILD_ID or any(img.word(main_base + off) != old for off, old, _ in all_sites):
        print("far objects: unsupported distance code, left out")
        return 0
    for off, _, text in all_sites:
        pc = main_base + off
        lifter.after[pc] = (lifter.after[pc] + "\n" if pc in lifter.after else "") + text
    print("far objects: the distance steps follow the Distant animation row (%d sites)" % len(all_sites))
    return len(all_sites)
