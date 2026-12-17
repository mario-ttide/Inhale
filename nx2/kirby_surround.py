"""5.1 from the game's own surround mix (Kirby and the Forgotten Land, Switch 2 Edition): docs/design.md, "5.1 from the
game's own mix", and host/kirby_surround.c.

The game's sound engine (nn::atk2) mixes in its surround mode: every voice into six channels (atk's order FL FR RL RR
FC LFE) of its effect buses' sub mix. Its route of a bus channel to the final mix (main+0x58aab0 on, the destination a
final mix: SetSubMixMixVolume at main+0x58aba0) is a fold to stereo written into the code:

  main+0x58ab50  source 2 to final 0, source 3 to final 1: 0.7071 (the rear pair into the front pair, -3 dB)
  main+0x58ab7c  any source to final 2..5: 0; every other pair: s8, the volume the engine computed for it

C after main+0x58ab9c (add x1, x8, #0x40: the final mix's address, the last instruction before the call) sets s0 to s8
while host/kirby_surround.c's kirby_surround_on says the game mixes for 5.1: each channel reaches its own final mix
channel at the engine's own volume. The device sink is widened to the six on the host's side (nn_audio.c AddDeviceSink).
With stereo the hook leaves s0 as the game made it.

The centre and the LFE (host/kirby_surround.c says what goes there). The engine's mix of a voice, CalcMixVolume
(main+0x583ce0: voice x0, its matrix x1, its output parameters x2, the source channel w4, the device w5), works out a
source channel's four corners and, in its pan mode, writes 0 to the centre and the LFE:

  main+0x583ffc  movi d9, #0 and movi d10, #0: the LFE (s9) and the centre (s10), after s14 FL, s11 FR, s13 RL, s12 RR
  main+0x58400c  ldr w8, [x8, #0xe4]: the device's layout (2: surround kept), on the pan mode's path alone
  main+0x5841d8  ldp d9, d8, [sp, #0x38]: the return, after the matrix (x19: 4 buses x atk's six) is filled

C after main+0x58400c (hook A) hands the four corners, the voice (x20), its parameters (x24), the channel (w21), the
output mode (w23) and the layout (w8) to kirby_surround_mix_a, which works out FL FR FC LFE; C after main+0x5841d8
(hook B) writes them into the dry bus's entries of the matrix (kirby_surround_mix_b). A voice of explicit volumes
(the engine's other mode) never reaches hook A, so hook B leaves its matrix as it is.

The hooks are C after instructions (lifter.after); the image the guest reads stays the game's. Each site's word is
checked: another build leaves them out, and says so.
"""

BUILD_ID = "395fc326c2e5b1651d937074f8cfd75de63184d9"
# (offset in main, the game's word): the words that make the fold, checked so another code leaves the hook out
FOLD = (
    (0x58ab50, 0x71000aff),   # cmp w23, #2
    (0x58ab6c, 0x52877c48),   # mov w8, #0x3be2 (0.7071's low half)
    (0x58ab80, 0x51000a88),   # sub w8, w20, #2
    (0x58aba0, 0x940dd910),   # bl SetSubMixMixVolume (to a final mix)
)
ROUTE = (0x58ab9c, 0x91010101)   # add x1, x8, #0x40

# CalcMixVolume's centre and LFE: words only checked, then the two hooks
MIX = (
    (0x583ffc, 0x2f00e409),   # movi d9, #0
    (0x584000, 0x2f00e40a),   # movi d10, #0
)
MIX_A = (0x58400c, 0xb940e508)   # ldr w8, [x8, #0xe4]
MIX_B = (0x5841d8, 0x6d43a3e9)   # ldp d9, d8, [sp, #0x38]

ROUTE_TEXT = ("{ extern int kirby_surround_on(void); "
              "if (kirby_surround_on()) c->vreg[0][0] = (uint32_t)c->vreg[8][0], c->vreg[0][1] = 0; }"
              "   /* (nx2/kirby_surround.py: the bus channel to its own final mix channel, no fold, with 5.1) */")


MIX_A_TEXT = ("{ extern void kirby_surround_mix_a(uint64_t voice, uint64_t param, uint32_t ch, uint32_t mode, "
              "uint32_t layout, uint64_t (*v)[2]); kirby_surround_mix_a(c->x[20], c->x[24], (uint32_t)c->x[21], "
              "(uint32_t)c->x[23], (uint32_t)c->x[8], c->vreg); }"
              "   /* (nx2/kirby_surround.py: a voice's front on three speakers and its LFE send, with 5.1) */")
MIX_B_TEXT = ("{ extern void kirby_surround_mix_b(uint64_t matrix); kirby_surround_mix_b(c->x[19]); }"
              "   /* (nx2/kirby_surround.py: the dry bus's entries take them) */")


def sites():
    """[(offset in main, the game's word, the C after it or None for a word only checked)]"""
    return ([(off, word, None) for off, word in FOLD + MIX] + [ROUTE + (ROUTE_TEXT,)]
            + [MIX_A + (MIX_A_TEXT,), MIX_B + (MIX_B_TEXT,)])


def install(lifter, img, main_base, build_id):
    """The hooks into lifter.after; returns how many (0 when this is another build or code)"""
    all_sites = sites()
    if build_id != BUILD_ID or any(img.word(main_base + off) != old for off, old, _ in all_sites):
        print("surround: unsupported sound engine route, left out")
        return 0
    hooked = 0
    for off, _, text in all_sites:
        if text is None:
            continue
        pc = main_base + off
        lifter.after[pc] = (lifter.after[pc] + "\n" if pc in lifter.after else "") + text
        hooked += 1
    print("surround: the sound engine's 5.1 mix reaches the final mix, its centre and LFE used, with 5.1 speakers "
          "(%d sites)" % hooked)
    return hooked
