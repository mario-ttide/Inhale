/* (inhale) The 3D frame at the output size (Kirby and the Forgotten Land, Switch 2 Edition): docs/design.md, "issue #1,
   dynamic resolution".

   The game's dynamic resolution takes its sizes from data: basil/ScnCommon.bin of the data title holds, at 0x97ca0, six
   docked levels as (index, width, height), 2560 x 1440 down to 854 x 480, which the game makes its scene targets at and
   steps between by GPU load. Its own pass then stretches the scene to the output. So at a 3840 x 2160 output the scene
   drew at 2560 x 1440 at most.

   As the file is read, the six sizes are scaled by the output's width over 2560 where the output is 16:9 and between
   2560 x 1440 and 7680 x 4320 (the largest 16:9 output there is, host/hos_wide_size.h; the game's own size table,
   main+0x9aaa70, ends at 3840 x 2160, and the game draws a larger scene all the same: docs/design.md, "the scene at
   5120 x 2880", and past it with its render targets' pool grown, "the render targets' pool at 8K"): at 3840 x 2160 they become 3840 x 2160 down to 1280 x 720. A picture of another shape (21:9, 32:9, 16:10: host/kirby_wide.c gives the cameras its
   ratio) takes the picture's shape, at least 1440 lines high and at most 7680 x 4320's pixels: 3440 x 1440 for a 3440 x
   1440 output, 5120 x 1440 for 5120 x 1440, 5120 x 2160 for 5120 x 2160 (docs/design.md, "issue #20"), and at least
   2560 wide: 2560 x 1600 for 1920 x 1200 (kirby_scn_shape). Another output keeps the game's sizes.

   The steps are off by default: all six levels get the first one's size, so the docked scene never steps down (at the
   output's size where it is scaled, at 2560 x 1440 at any other output). At 3840 x 2160 the game stepped to 3360 x 1890
   with an RX 7900 XTX at 2.9 ms of a 16.6 ms frame: the steps cost sharpness on a PC that has no need of them.
   HOS_DYNAMIC_RES=1 (or the menu's Dynamic resolution row) gives the game's steps back. The handheld profile (the menu's Profile row, HOS_HANDHELD) keeps the
   file as the game ships it, steps and all: it draws from another set of sizes (1920 x 1080 down), but was seen at a
   docked level's size too, so the fixed size is not given to it. The table's bytes are checked first: another version
   of the file is left as it is, and says so.

   The handheld set follows the docked levels in the file: five sizes, 1920 x 1080, 1600 x 900, 1120 x 630, 960 x 540,
   640 x 360. The game does not step down it under this PC's GPU load (docs/design.md, "handheld on a slow GPU"), so
   HOS_SCENE_HEIGHT=<lines> (or the menu's Handheld scene size row) holds the handheld scene at one size, 16:9, 360 to 1080 lines (the set's smallest and
   largest): all five sizes become it. Under 720 lines the game upscales the scene with its network, which a card
   without it gets as a plain stretch (gpu/vk/kirby_upscale.h). */
#ifndef INHALE_ENV_H   /* (env_on: the switches' one rule) */
#include "../gpu/vk/compat/inhale_env.h"
#endif
#include "kirby_option.h"   /* (the rows over HOS_DYNAMIC_RES and HOS_SCENE_HEIGHT: kirby_option) */
#include <math.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

void hos_log(const char *fmt, ...);
uint32_t hos_output_size(int height);   /* nn_applet.c */
extern volatile uint64_t hos_wide_out;  /* hos_main.c: the picture of another shape, height << 32 | width, or 0 */
extern volatile float hos_wide_ratio;   /* hos_main.c: its ratio, 0 at 16:9 */
int hos_handheld(void);                 /* nn_applet.c */

#define KIRBY_SCN_TABLE 0x97ca0
#define KIRBY_SCN_LEVELS 6
/* (index, width, height) of each docked level, as the game ships them */
static const uint32_t kirby_scn_levels[KIRBY_SCN_LEVELS * 3] = {
    0, 2560, 1440, 1, 2240, 1260, 2, 1862, 1048, 3, 1536, 864, 4, 1280, 720, 5, 854, 480,
};
/* the handheld set, right after them: (width, height) of each of its five sizes */
#define KIRBY_SCN_HANDHELD (KIRBY_SCN_TABLE + (int64_t)sizeof kirby_scn_levels)
static const uint32_t kirby_scn_handheld[] = {
    1920, 1080, 1600, 900, 1120, 630, 960, 540, 640, 360,
};

/* Where the `size` bytes at file offset `table` lie in a read of [off, off + n) of guest: -1 when the file is not
   ScnCommon.bin, the read does not hold all of them, or they are not `known` (said, as `what`) */
static int64_t kirby_scn_at(const char *guest, int64_t off, const uint8_t *buf, uint64_t n, int64_t table,
                            const void *known, size_t size, const char *what) {
    static const char name[] = "/basil/ScnCommon.bin";
    const size_t len = guest ? strlen(guest) : 0, tail = sizeof name - 1;
    if (len < tail || strcmp(guest + len - tail, name)) return -1;
    const int64_t at = table - off;
    if (at < 0 || (uint64_t)at + size > n) return -1;   /* (not this read, or not all of it in it) */
    if (memcmp(buf + at, known, size)) {
        hos_log("kirby: %s: the %s at %#x are not the ones known: left as they are", guest, what, (unsigned)table);
        return -1;
    }
    return at;
}

/* The read of [off, off + n) of a file the game opened as guest, now in buf: the table rewritten in it when it is
   there whole. Returns 1 when the sizes were changed. shaped: out_w x out_h is the picture's own shape (kirby_scn_shape),
   taken whatever its ratio. */
int kirby_scn_patch(const char *guest, int64_t off, uint8_t *buf, uint64_t n, uint32_t out_w, uint32_t out_h, int fixed,
                    int shaped) {
    const int64_t at = kirby_scn_at(guest, off, buf, n, KIRBY_SCN_TABLE, kirby_scn_levels, sizeof kirby_scn_levels,
                                    "frame sizes");
    if (at < 0) return 0;
    uint32_t v[KIRBY_SCN_LEVELS * 3];
    memcpy(v, buf + at, sizeof v);
    const int bigger = shaped ? out_w && out_h : (uint64_t)out_w * 9 == (uint64_t)out_h * 16 && out_w > 2560 && out_w <= 7680;
    if (!bigger && !fixed) return 0;
    for (int k = 0; k < KIRBY_SCN_LEVELS; k++) {
        const int from = fixed ? 0 : k;
        const uint32_t w = kirby_scn_levels[from * 3 + 1], h = kirby_scn_levels[from * 3 + 2];
        v[k * 3 + 1] = bigger ? (uint32_t)((uint64_t)w * out_w / 2560) & ~1u : w;
        v[k * 3 + 2] = bigger ? (uint32_t)((uint64_t)h * out_h / 1440) & ~1u : h;
    }
    memcpy(buf + at, v, sizeof v);
    hos_log("kirby: 3D frame %ux%u down to %ux%u%s", v[1], v[2], v[KIRBY_SCN_LEVELS * 3 - 2], v[KIRBY_SCN_LEVELS * 3 - 1],
            fixed ? " (fixed: HOS_DYNAMIC_RES=1 for the game's steps)" : "");
    return 1;
}

/* The same read, for the handheld set: each of its five sizes becomes the 16:9 size of `height` lines, held to 360 to
   1080 lines, each side even. 0: left as read. Returns 1 when the sizes were changed. */
int kirby_scn_handheld_patch(const char *guest, int64_t off, uint8_t *buf, uint64_t n, uint32_t height) {
    if (!height) return 0;
    const int64_t at = kirby_scn_at(guest, off, buf, n, KIRBY_SCN_HANDHELD, kirby_scn_handheld,
                                    sizeof kirby_scn_handheld, "handheld frame sizes");
    if (at < 0) return 0;
    height = (height < 360 ? 360 : height > 1080 ? 1080 : height) & ~1u;
    const uint32_t size[2] = {(height * 16 / 9) & ~1u, height};
    for (size_t k = 0; k < sizeof kirby_scn_handheld; k += sizeof size) memcpy(buf + at + k, size, sizeof size);
    hos_log("kirby: 3D frame %ux%u (handheld, fixed: Handheld scene size or HOS_SCENE_HEIGHT)", size[0], size[1]);
    return 1;
}

/* The scene for a picture of pw x ph: its shape, at least 1440 lines (the game's own) and at most 7680 x 4320's pixels (the
   largest output; drawn with the render targets' pool grown, kirby_rt_pool_bytes: docs/design.md, "the render targets'
   pool at 8K"), each side even. And at least 2560 wide, for a picture narrower than 16:9: the
   game draws the HUD and menus over the 2560 x 1440 the window shows of its texture, in a pass whose depth target has
   the scene's size, and a pass ends where its smallest target does. With a 2304 x 1440 scene (16:10) the HUD's right
   tenth was not drawn (docs/design.md, "16:10: the HUD cut at the scene's width") */
void kirby_scn_shape(uint32_t pw, uint32_t ph, uint32_t *w, uint32_t *h) {
    double s = ph && ph < 1440 ? 1440.0 / ph : 1.0;
    const double px = (double)pw * ph * s * s, most = 7680.0 * 4320.0;
    if (px > most) s *= sqrt(most / px);
    *w = (uint32_t)(pw * s) & ~1u, *h = (uint32_t)(ph * s) & ~1u;
    if (pw && *w < 2560) *w = 2560, *h = (uint32_t)((uint64_t)2560 * ph / pw) & ~1u;
}

/* The docked scene's size for this run: the output's, or the picture's of another shape (kirby_scn_shape). Returns
   shaped: the picture is of its own shape (handheld: never, the file as read, as at 16:9) */
static int kirby_scene_size(uint32_t *w, uint32_t *h) {
    *w = hos_output_size(0), *h = hos_output_size(1);
    const uint64_t wide = hos_wide_out;
    const int shaped = hos_wide_ratio > 0.0f && wide && !hos_handheld();
    if (shaped) kirby_scn_shape((uint32_t)wide, (uint32_t)(wide >> 32), w, h);
    /* (at most 7680 x 4320's pixels, the largest output: hos_wide_size.h) */
    else if ((uint64_t)*w * *h > 7680ull * 4320) kirby_scn_shape(*w, *h, w, h);
    return shaped;
}

/* The render targets' memory pool (nx2/kirby_rt_pool.py): the game makes it at boot, 0x60000000 bytes (1.5 GB), and
   takes the scene's targets, the HUD's and the menus' from it. The first stage fills it to 622 MB at 2560 x 1440, 864 at
   3840 x 2160, 1319 at 5120 x 2880 and 2556 at 7680 x 4320 (docs/design.md, "the render targets' pool by the PC's
   memory"): about 380 MB and 66 MB a million pixels of the scene. The game's own 1.5 GB is 2.5 times its need at
   2560 x 1440, its own size; at 5120 x 2880 it is 1.16 times, and past that it is full (a black picture under a blank
   HUD: "the render targets' pool at 8K").

   So past 2560 x 1440 the pool is that need times a margin by the PC's RAM (kirby_ram_mb): the game's own 2.5 with 48 GB
   or more, 1.75 with 24 GB or more, 1.35 below (or not known), never under the game's 1.5 GB and at most
   KIRBY_RT_POOL_MOST_MB; in 16 MB steps. The margin costs RAM: the process's private memory grew by about as much as
   the pool (1.7 GB more for 1.9 GB more at 5120 x 2880), hence a margin by the RAM. The handheld profile keeps the game's. HOS_RT_POOL_MB=<MB> sets
   it (64 MB to KIRBY_RT_POOL_MOST_MB; past 4 GB the game's word for the size is widened, kirby_pool_size_wide). The pool's storage comes out of the heap the game maps first at boot (0xa8f2ec30
   bytes, 2703 MB), which grows by as much (kirby_rt_heap_bytes), and the game is told of as much more memory in all
   (kirby_memory_more) */
#define KIRBY_RT_POOL_GAME_MB 1536ull
#define KIRBY_RT_POOL_MOST_MB 16384ull   /* (past 4 GB through kirby_pool_size_wide: the game kept the size in 32 bits) */
uint64_t kirby_ram_mb(void);   /* kirby_mem.c: the PC's RAM in MB, 0 not known */
/* The margin over the pool's need for `ram_mb` of RAM, in hundredths */
static unsigned kirby_rt_margin(uint64_t ram_mb) {
    return ram_mb >= 48 * 1024 ? 250 : ram_mb >= 24 * 1024 ? 175 : 135;
}
static uint64_t kirby_rt_pool_for(void) {
    const uint64_t game = KIRBY_RT_POOL_GAME_MB << 20;
    const char *e = getenv("HOS_RT_POOL_MB");
    const long mb = e ? strtol(e, NULL, 10) : 0;
    if (mb >= 64 && (uint64_t)mb <= KIRBY_RT_POOL_MOST_MB) return (uint64_t)mb << 20;
    if (hos_handheld()) return game;
    uint32_t w, h;
    kirby_scene_size(&w, &h);
    const uint64_t px = (uint64_t)w * h;
    if (px <= 2560ull * 1440) return game;
    const uint64_t need_mb = 380 + 66 * px / 1000000, want_mb = need_mb * kirby_rt_margin(kirby_ram_mb()) / 100;
    uint64_t v = want_mb > KIRBY_RT_POOL_GAME_MB ? ((want_mb << 20) + 0xffffffull) & ~0xffffffull : game;
    if (v > KIRBY_RT_POOL_MOST_MB << 20) v = KIRBY_RT_POOL_MOST_MB << 20;
    return v;
}
/* (host/hos_main.c, at boot, after the picture's size is known) The memory the game is told it has more than the
   console's 9809 MB: what the heap grows by, so the game has as much free as on the console; and with 24 GB of RAM or
   more 1 GB, with 48 GB or more 4 GB, so that a stage that maps more than the first one never finds none free (the
   game's mapped pages reach 8.7 GB at 7680 x 4320 in the first stage). Nothing for the other game, or when
   HOS_MEMORY_MB sets the total */
uint64_t kirby_memory_more(void) {
    const char *mem_env = getenv("HOS_MEMORY_MB");   /* (inhale) */
    if (mem_env && *mem_env) return 0;   /* (inhale) */
    const uint64_t ram = kirby_ram_mb();
    const uint64_t spare = ram >= 48 * 1024 ? 4096 : ram >= 24 * 1024 ? 1024 : 0;
    return kirby_rt_pool_for() - (KIRBY_RT_POOL_GAME_MB << 20) + (spare << 20);
}
/* x8 at main+0x66dce8, the pool's size: the game's 0x60000000, or kirby_rt_pool_for's. Any other value is left */
uint64_t kirby_rt_pool_bytes(uint64_t game) {
    if (game != 0x60000000ull) return game;
    const uint64_t v = kirby_rt_pool_for();
    hos_log("kirby: render targets' pool %llu MB (the game's %llu MB)", (unsigned long long)(v >> 20),
            (unsigned long long)(game >> 20));
    return v;
}
/* x1 and x20 at main+0x661c34, the size of the heap the pool's storage comes from: the game's, grown (or shrunk) by
   what the pool differs from the game's. Any other value is left */
uint64_t kirby_rt_heap_bytes(uint64_t game) {
    if (game != 0xa8f2ec30ull) return game;
    const uint64_t v = game + kirby_rt_pool_for() - 0x60000000ull;
    if (v != game)
        hos_log("kirby: the graphics heap %llu MB (the game's %llu MB), for the render targets' pool",
                (unsigned long long)(v >> 20), (unsigned long long)(game >> 20));
    return v;
}

/* x8 at main+0x664200 and x3 at main+0x6642a8, the game's root allocator's most (0x24a000000 bytes) and its address
   space (0x500000000): both heaps come from it, so each grows by what the pool differs from the game's. Any other value
   is left */
uint64_t kirby_rt_root_bytes(uint64_t game) {
    if (game != 0x24a000000ull && game != 0x500000000ull) return game;
    return game + kirby_rt_pool_for() - 0x60000000ull;
}
/* A memory pool's size in 64 bits (nx2/kirby_rt_pool.py). main+0x844318 writes it to its NVN builder record as a word
   (str w22, [sp, #4]) and main+0x63e7e8 reads that word for nvnMemoryPoolBuilderSetStorage, so a pool of 4 GB or more
   came out 4 GB smaller. The write notes the whole size and the guest address of the word, on the thread that makes
   the pool; the read gets the whole size back when it reads that address and the same low 32 bits, once. Any other
   read keeps its word */
static _Thread_local uint64_t kirby_pool_at, kirby_pool_size;
void kirby_pool_size_note(uint64_t at, uint64_t size) {
    kirby_pool_at = at;
    kirby_pool_size = size;
}
uint64_t kirby_pool_size_wide(uint64_t at, uint64_t word) {
    const uint64_t v = kirby_pool_at == at && (uint32_t)kirby_pool_size == (uint32_t)word ? kirby_pool_size : word;
    kirby_pool_at = 0;
    return v;
}

/* nn_fs.c's read, for each file read: the output size, the profile and HOS_DYNAMIC_RES asked only for the one file */
void kirby_read_done(const char *guest, int64_t off, uint8_t *buf, uint64_t n) {
    if (!guest || !strstr(guest, "ScnCommon")) return;
    uint32_t w, h;
    const int shaped = kirby_scene_size(&w, &h);
    /* (the Dynamic resolution row, kirby_dynamic_res=, under HOS_DYNAMIC_RES) */
    const int steps = kirby_option("HOS_DYNAMIC_RES", kirby_dynamic_res, 0);
    kirby_scn_patch(guest, off, buf, n, w, h, !hos_handheld() && !steps, shaped);
    /* (handheld: the scene held at HOS_SCENE_HEIGHT lines, else the Handheld scene size row's (handheld_scene_size=:
       0 the game's sizes, 1 900, 2 720, 3 540, 4 360), unless the game's steps are asked for) */
    static const int row_lines[] = {0, 900, 720, 540, 360};
    int lines = env_int("HOS_SCENE_HEIGHT", -1);   /* (unset, empty or not a number: the row's) */
    if (lines < 0) {
        const int row = HOS_SETTING_START(handheld_scene_size, 0);
        lines = row >= 0 && row < 5 ? row_lines[row] : 0;
    }
    if (hos_handheld() && lines > 0 && !steps)
        kirby_scn_handheld_patch(guest, off, buf, n, (uint32_t)lines);
    void kirby_shadow_read(const char *guest, int64_t off, uint8_t *buf, uint64_t n);   /* (the shadow map's size: kirby_shadow.c) */
    kirby_shadow_read(guest, off, buf, n);
}
