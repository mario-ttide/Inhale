"""Full detail models: the models' full mesh at every distance, never their coarser one (Kirby and the Forgotten Land,
Switch 2 Edition): docs/design.md, "Full detail models".

Each shape of a model (BFRES v9, FSHP) has its meshes at +0x18, 0x38 bytes each, and their count in the byte at +0x5b. Of
the 31,001 shapes in the game's 4,644 model files, 12,538 have two: mesh 0 the model as made, mesh 1 a coarser copy of it
over the same vertices (at most as many indices as mesh 0, about half in most: 5,758 of them between 0.45 and 0.55 of
mesh 0's), which the game draws when the model is far off. None has more than two. Two places in main choose which mesh to
draw, each taking a level, keeping it under the shape's count and reading that mesh:

  main+0x5ae7f0  a shape's draw (a virtual function: vtable 0x82bb85c8, +0x60), the level in w4:
                   ldrb w10, [x10, #0x5b] / sub w11, w10, #1 / cmp w10, w4
                   main+0x5ae814  csel w10, w4, w11, gt         w10: the mesh   then smaddl x0, w10, #0x38, x9
  main+0x82e500  the instanced draw: its instances are sorted into seven buckets, 0 to 3 the levels by distance,
                 4 the third level again, 5 and 6 other passes (the level 0, or 1 for a pass kind 6); for each bucket:
                   ldrb w10, [x9, #0x5b] / sub w10, w10, #1 / cmp w8, w10
                   main+0x82e854  csel w8, w8, w10, lt           w8: the mesh   then two draws read it (sxtw x20, w8
                                                                                and smaddl x0, w8, #0x38, x9)

C after each csel reads kirby_lod_model_full (host/kirby_lod_model.c: the Graphics tab's Full detail models row, every
present) and at 1 makes the mesh 0. The level the game chose is left in every other place (the bucket's instance count,
its pass). While HOS_KIRBY_LOD_MODEL_LOG=1 (kirby_lod_model_log_on) the C first counts how many draws the game gave a
coarser mesh. The hooks are C after the instructions (lifter.after), so the functions keep the guest context
(nx2/guest_locals.py keep_spliced); the image the guest reads stays the game's. Each site's word is checked: another build
leaves them out, and says so.
"""

BUILD_ID = "395fc326c2e5b1651d937074f8cfd75de63184d9"
# (offset in main, the game's word, the register that holds the mesh after it, which site for the log)
SITES = (
    (0x5ae814, 0x1a8bc08a, 10, 0),   # csel w10, w4, w11, gt: a shape's draw
    (0x82e854, 0x1a8ab108, 8, 1),    # csel w8, w8, w10, lt: the instanced draw
)


def site_text(reg, site):
    return ("{ extern int kirby_lod_model_full, kirby_lod_model_log_on; extern void kirby_lod_model_level(int, uint32_t); "
            "if (kirby_lod_model_log_on) kirby_lod_model_level(%d, (uint32_t)c->x[%d]); "
            "if (kirby_lod_model_full) c->x[%d] = 0; }"
            "   /* (nx2/kirby_lod_model.py: mesh 0, the full one, at Full detail models) */" % (site, reg, reg))


def sites():
    """[(offset in main, the game's word, the C after it)]"""
    return [(off, old, site_text(reg, site)) for off, old, reg, site in SITES]


def install(lifter, img, main_base, build_id):
    """The hooks into lifter.after; returns how many (0 when this is another build or code)"""
    all_sites = sites()
    if build_id != BUILD_ID or any(img.word(main_base + off) != old for off, old, _ in all_sites):
        print("model detail: unsupported mesh choice code, left out")
        return 0
    for off, _, text in all_sites:
        pc = main_base + off
        lifter.after[pc] = (lifter.after[pc] + "\n" if pc in lifter.after else "") + text
    print("model detail: the mesh drawn follows the Full detail models row (%d sites)" % len(all_sites))
    return len(all_sites)
