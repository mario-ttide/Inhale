"""The render targets' memory pool at the scene's size (Kirby and the Forgotten Land, Switch 2 Edition).

At boot the game makes its memory pools one after another (main+0x66dc00 and on: each a size, a name and flags on the
stack, then main+0x84445c). The one for the render targets is 0x60000000 bytes (1.5 GB), a constant moved into w8 at
main+0x66dce8, and the scene's targets, the HUD's and the menus' are all placed in it. A 5120 x 2880 scene fits; a
7680 x 4320 one filled it as the first stage loaded, and the targets made after got no memory (nvnTextureInitialize with
no pool: a black picture under a blank HUD).

The pool's storage is taken from the heap the game maps first (main+0x661ba0: 0xa8f2ec30 bytes, 2703 MB, in w1 for the
allocator's call and in w20 for the heap's own record, at main+0x661c34; the second heap, 2900 MB, is the textures'
pool whole). A pool of 2047 MB still fit in it and lacked room for 18 targets; one of 2112 MB made the game stop
(svcBreak) on a later allocation, one of 3456 MB found no storage at all.

The patch: C after the pool's move hands x8 to host/kirby_res.c kirby_rt_pool_bytes, which scales it with the scene's
pixels past 5120 x 2880 (or HOS_RT_POOL_MB) and leaves it otherwise; C after the heap's last movk hands x1 and x20 to
kirby_rt_heap_bytes, which grows the heap by as much. The size is the host's at boot, so the output resolution
chosen in the menu takes effect at the next start, as the scene's size already does (it is read once, from ScnCommon.bin).

The game keeps a pool's size in 32 bits on the way to NVN: main+0x844318 (each pool's making) writes the size, a
64-bit register (x22), into the low word of its builder record ({flags, size, storage} at sp: str w22, [sp, #4] at
main+0x844438), and main+0x63e7e8 reads it back as a word for nvnMemoryPoolBuilderSetStorage (ldr w2, [x19, #4] at
main+0x63e834). A pool of 6432 MB became one of 2336 MB, and the textures' pool after it found no storage. Everything
else on the way holds it in 64 bits: the storage's allocation (x22 to the heap's allocator), the pool object's record
(+0x128), the targets' allocator (main+0x86a360 and main+0x86aa80, {size, storage} as two doublewords), and the host's
nvn_pool. So C after the write notes the whole size and where it went (kirby_pool_size_note), and C after the read
gives the whole size back when the word read is the one written there (kirby_pool_size_wide): the size reaches NVN in
64 bits. A pool under 4 GB reads back as before.

Both heaps come from the game's root allocator (main+0x2c10e38, made by main+0x6641e0): it allows 0x24a000000 bytes
(9376 MB) at most, or the memory the system says is free if less, in 0x500000000 bytes (20 GB) of address space. The
two heaps take 5603 MB of it and the rest of the game the remainder; with the first heap grown past 4 GB they did not
fit (a 6432 MB pool: the textures' heap, the second, got no memory). C after each constant grows it by what the pool
grows (kirby_rt_root_bytes), so the rest of the game keeps what it has on the console; the memory the system reports
grows by as much (kirby_memory_more).

Gated on main's build id and the six words; another build leaves it out, and says so.
"""

BUILD_ID = "395fc326c2e5b1651d937074f8cfd75de63184d9"
# (offset in main, the game's word, the C after it)
SITES = (
    (0x66dce8, 0x52ac0008,   # mov w8, #0x60000000   (then stp x23, x8, [sp, #0x1b8]: the pool's size)
     "{ extern uint64_t kirby_rt_pool_bytes(uint64_t game); c->x[8] = kirby_rt_pool_bytes(c->x[8]); }"
     "   /* (nx2/kirby_rt_pool.py: the render targets' pool at the scene's size) */"),
    (0x661c34, 0x72b51e54,   # movk w20, #0xa8f2, lsl #16   (w1 and w20: 0xa8f2ec30, then blr x8: the heap it comes from)
     "{ extern uint64_t kirby_rt_heap_bytes(uint64_t game); c->x[1] = c->x[20] = kirby_rt_heap_bytes(c->x[20]); }"
     "   /* (nx2/kirby_rt_pool.py: the heap grown with the pool) */"),
    (0x844438, 0xb90007f6,   # str w22, [sp, #4]   (the pool builder record's size: a word of the 64-bit x22)
     "{ extern void kirby_pool_size_note(uint64_t at, uint64_t size); kirby_pool_size_note(c->x[31] + 4, c->x[22]); }"
     "   /* (nx2/kirby_rt_pool.py: a pool's size in 64 bits) */"),
    (0x63e834, 0xb9400662,   # ldr w2, [x19, #4]   (that word, for nvnMemoryPoolBuilderSetStorage's size)
     "{ extern uint64_t kirby_pool_size_wide(uint64_t at, uint64_t word); c->x[2] = kirby_pool_size_wide(c->x[19] + 4, c->x[2]); }"
     "   /* (nx2/kirby_rt_pool.py: a pool's size in 64 bits) */"),
    (0x664200, 0xf2c00048,   # movk x8, #2, lsl #32   (x8: 0x24a000000, the root allocator's most, then str x8, [x0, #0xb0])
     "{ extern uint64_t kirby_rt_root_bytes(uint64_t game); c->x[8] = kirby_rt_root_bytes(c->x[8]); }"
     "   /* (nx2/kirby_rt_pool.py: the root allocator grown with the pool) */"),
    (0x6642a8, 0xd2c000a3,   # mov x3, #0x500000000   (the root allocator's address space)
     "{ extern uint64_t kirby_rt_root_bytes(uint64_t game); c->x[3] = kirby_rt_root_bytes(c->x[3]); }"
     "   /* (nx2/kirby_rt_pool.py: the root allocator grown with the pool) */"),
)


def install(lifter, img, main_base, build_id):
    """The hooks into lifter.after; returns how many (0 when this is another build or code)"""
    if build_id != BUILD_ID or any(img.word(main_base + off) != old for off, old, _ in SITES):
        print("render target pool: unsupported pool code, left out")
        return 0
    for off, _, text in SITES:
        pc = main_base + off
        lifter.after[pc] = (lifter.after[pc] + "\n" if pc in lifter.after else "") + text
    print("render target pool: its size at the scene's, its heap grown with it, pool sizes in 64 bits (%d sites)" % len(SITES))
    return len(SITES)
