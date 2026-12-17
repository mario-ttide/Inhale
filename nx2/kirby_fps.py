"""Frame rates past 60: the game's frame period and its step scaled by 60/N (Kirby and the Forgotten Land, Switch 2
Edition): docs/design.md, "a frame rate of 120" and "frame rates past 120".

The main loop (main+0x6537e0) waits at the end of each frame until a whole number of 16 666 666 ns periods has passed
since its start tick, and in its variable step mode (2, play) makes the frame's step (+0x6c, in 60ths of a second) from
the periods that passed since the last frame began: at least 1, averaged over 4 frames, up to the ceiling +0x34
(host/kirby_fps.c; docs/design.md, "issue #22, a frame rate above 60" and "issue #26, a frame rate of 30"). The period is
written into the code: twelve mov/movk pairs (eight of the period, four of its negative), in the step's computation for
each mode and in the end-of-frame wait.

C after each pair's movk hands the register to host/kirby_fps.c's kirby_fps_period, which gives 60/N of the period while
the Frame rate rows (or HOS_KIRBY_FPS) choose a rate N over 60 (120, or Match frame rate cap's 144 to 1000) and the
controller (x19 at every site) is in mode 2, and the game's value otherwise. C after
the scvtf that makes the step from the count of periods (main+0x659374, mode 2's path only) hands it to kirby_fps_step,
which scales it by 60/N on the same condition: a count of Nths becomes the 60ths the game's readers of the step expect,
so a frame of 8.3 ms steps 0.5. The fixed step modes (0 and 1: the opening movie, loads) keep the game's period.

The hooks are C after the instructions (lifter.after); the image the guest reads stays the game's. Each site's word is
checked: another build leaves them out, and says so.
"""

BUILD_ID = "395fc326c2e5b1651d937074f8cfd75de63184d9"


def _movk(rd, imm16, shift, x):
    """the word of movk <w|x>rd, #imm16, lsl #shift"""
    return (0xf2800000 if x else 0x72800000) | ((shift // 16) << 21) | (imm16 << 5) | rd


# (offset in main, register, the movk's word): the movk that ends each of the twelve pairs
PERIODS = (
    (0x659288, 0, _movk(0, 0xfe, 16, False)),
    (0x659300, 0, _movk(0, 0xfe, 16, False)),
    (0x65934c, 10, _movk(10, 0xfe, 16, False)),
    (0x659358, 10, _movk(10, 0xff01, 16, True)),
    (0x6593dc, 10, _movk(10, 0xfe, 16, False)),
    (0x6593e8, 8, _movk(8, 0xff01, 16, True)),
    (0x659430, 0, _movk(0, 0xfe, 16, False)),
    (0x659514, 10, _movk(10, 0xfe, 16, False)),
    (0x659520, 10, _movk(10, 0xff01, 16, True)),
    (0x659d7c, 0, _movk(0, 0xfe, 16, False)),
    (0x659dc8, 10, _movk(10, 0xfe, 16, False)),
    (0x659dd4, 10, _movk(10, 0xff01, 16, True)),
)
STEP = (0x659374, 0x1e220100)   # scvtf s0, w8: mode 2's step, the periods since the last frame began (at least 1)


def period_text(reg):
    return ("{ extern uint64_t kirby_fps_period(uint64_t controller, uint64_t game); "
            "c->x[%d] = kirby_fps_period(c->x[19], c->x[%d]); }"
            "   /* (nx2/kirby_fps.py: the frame period, halved at 120) */" % (reg, reg))


STEP_TEXT = ("{ extern void kirby_fps_step(uint64_t controller, void *s0); kirby_fps_step(c->x[19], c->vreg[0]); }"
             "   /* (nx2/kirby_fps.py: the step in 60ths, halved at 120) */")


def sites():
    """[(offset in main, the game's word, the C after it)]"""
    return [(off, word, period_text(reg)) for off, reg, word in PERIODS] + [STEP + (STEP_TEXT,)]


def install(lifter, img, main_base, build_id):
    """The hooks into lifter.after; returns how many (0 when this is another build or code). They cost a call and a
    compare a frame and change nothing unless the Frame rate is 120"""
    all_sites = sites()
    if build_id != BUILD_ID or any(img.word(main_base + off) != old for off, old, _ in all_sites):
        print("frame rate past 60: unsupported frame loop, left out")
        return 0
    for off, _, text in all_sites:
        pc = main_base + off
        lifter.after[pc] = (lifter.after[pc] + "\n" if pc in lifter.after else "") + text
    print("frame rate past 60: the frame period and step follow the Frame rate rows (%d sites)" % len(all_sites))
    return len(all_sites)
