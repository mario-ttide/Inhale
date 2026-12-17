/* (inhale) Draw distance: how far from the camera characters and scenery are drawn (Kirby and the Forgotten Land, Switch
   2 Edition): docs/design.md, "Draw distance".

   Each stage's ubin/Step/Map/<area>/<stage>/<step>/Attr_Attr.bin.cmp (a u32, the size unpacked, then an LZ4 frame of a
   YAML XBIN: a map of 50 keys) holds four distances in the game's units, floats:

     ActorFadeStartDistance      80    a character (an enemy, an item) starts to fade out past it
     ActorCullingStartDistance   90    and is not drawn past it
     DecorFadeStartDistance     165    the same for scenery placed on the map (decor: plants, rocks, props)
     DecorCullingStartDistance  175

   The stage's IsUseLodCulling turns them on: 19 of the 314 stage files do, the large ones (the world map, the Arena,
   wide parts of the stages), with their own values (60 to 450). Past them the game fades and drops what it would draw,
   which shows as things popping in at the edge of a wide view; with IsUseLodCulling off they cull nothing (distances
   an eighth of the game's changed no picture of the first stage's walk). Six Star-Crossed World stages also cull the land
   itself far off (IsEnableFarDistCulling): FarDistCullingDist, faded over FarDistFadeRangeMin to Max (200 to 500).

   As the game opens such a file, the distances (the four, and the far cull's three where the stage has them) are
   multiplied by the Graphics tab's Draw distance (HOS_OPT_KIRBY_LOD: 0 the game's, 1 x2, 2 x4, 3 x8; HOS_KIRBY_LOD=0..3
   stands over it) and the file is served from cache/lod/ in the game folder: the frame unpacked, the distances written,
   the bytes packed again as LZ4 blocks stored as they are (the game's decoder takes those: nx2/kirby_prompts.py stores
   its archives so), behind the frame's own header. A frame with checksums or a dictionary, a map that is not the shape
   known or one of the four not a float leaves the file the game's, and says so once.
   The files are read as a stage loads, so a change applies at the next area. */
#include "hos.h"
#include "hos_paths.h"
#include "../gpu/vk/vk_api.h"   /* (HOS_OPT_KIRBY_LOD) */
#ifndef INHALE_ENV_H
#include "../gpu/vk/compat/inhale_env.h"
#endif
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define WIN32_LEAN_AND_MEAN
#include <windows.h>

int rx_option(int id, int otherwise);   /* rx_backend.c */

#define LOD_LEVELS 4
static const int lod_scale[LOD_LEVELS] = {1, 2, 4, 8};
static const char *const lod_keys[7] = {"ActorFadeStartDistance", "ActorCullingStartDistance", "DecorFadeStartDistance",
                                        "DecorCullingStartDistance",
                                        /* (in some stages only: the land's own far cull, and the range it fades over) */
                                        "FarDistCullingDist", "FarDistFadeRangeMin", "FarDistFadeRangeMax"};
#define LOD_MAX_FILE (1u << 20)   /* (the stage files are about 3 KB unpacked; anything far larger is not one) */

/* The choice: HOS_KIRBY_LOD=0..3 over the menu's row (any other value is no choice) */
int kirby_lod_level(void) {
    static int env = -2;
    if (env == -2) env = env_int("HOS_KIRBY_LOD", -1);
    if (env >= 0 && env < LOD_LEVELS) return env;
    const int row = rx_option(HOS_OPT_KIRBY_LOD, 0);
    return row >= 0 && row < LOD_LEVELS ? row : 0;
}

static uint32_t rd32(const uint8_t *p) { return (uint32_t)p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24; }
static void wr32(uint8_t *p, uint32_t v) { p[0] = (uint8_t)v, p[1] = (uint8_t)(v >> 8), p[2] = (uint8_t)(v >> 16), p[3] = (uint8_t)(v >> 24); }

/* One LZ4 block of n bytes at in, unpacked after the out_n bytes already in out (matches may reach back into them).
   Returns the new length, or -1 when the block is not well formed or passes cap */
static int64_t lz4_block(const uint8_t *in, size_t n, uint8_t *out, size_t out_n, size_t cap) {
    size_t i = 0, o = out_n;
    while (i < n) {
        const unsigned token = in[i++];
        size_t lit = token >> 4;
        if (lit == 15) for (unsigned b = 255; b == 255 && i < n; lit += b) b = in[i++];
        if (lit > n - i || lit > cap - o) return -1;
        memcpy(out + o, in + i, lit), i += lit, o += lit;
        if (i == n) break;   /* (the last sequence: literals alone) */
        if (n - i < 2) return -1;
        const size_t back = in[i] | in[i + 1] << 8;
        i += 2;
        size_t len = token & 15;
        if (len == 15) for (unsigned b = 255; b == 255 && i < n; len += b) b = in[i++];
        len += 4;
        if (!back || back > o || len > cap - o) return -1;
        for (size_t k = 0; k < len; k++, o++) out[o] = out[o - back];   /* (may overlap: byte by byte) */
    }
    return (int64_t)o;
}

/* The XBIN's YAML map as these files have it: "XBIN" at 0, "YAML" at 0x18, the entry count at 0x28, then for each entry
   two u32 at 0x2c + 8 i, self-relative: the key (a u32 length, then its bytes) at that word's place plus it, the value
   (a u32 type, 3 a float; its value 8 bytes in) at the second word's place plus it. Where the float of key is, or -1 */
static int64_t yaml_float(const uint8_t *d, size_t n, const char *key) {
    if (n < 0x2c || memcmp(d, "XBIN", 4) || memcmp(d + 0x18, "YAML", 4)) return -1;
    const uint32_t count = rd32(d + 0x28), klen = (uint32_t)strlen(key);
    if (count > (n - 0x2c) / 8) return -1;
    for (uint32_t i = 0; i < count; i++) {
        const size_t p = 0x2c + 8 * (size_t)i;
        const size_t k = p + rd32(d + p), v = p + 4 + rd32(d + p + 4);
        if (k + 4 > n || rd32(d + k) != klen || k + 4 + klen > n || memcmp(d + k + 4, key, klen)) continue;
        if (v + 12 > n || rd32(d + v) != 3) return -1;   /* (the key, but not a float) */
        return (int64_t)(v + 8);
    }
    return -1;
}

/* The file's bytes (in, n) with the distances times scale (the four, and the far cull's three where the stage has them),
   as a new file in *out (malloc'd), its length returned; 0 when it is not one this knows (why says what). shipped, when
   not NULL, gets the seven as the file had them, -1 for one it does not have */
size_t kirby_lod_rewrite(const uint8_t *in, size_t n, int scale, uint8_t **out, const char **why, float shipped[7]) {
    *out = NULL;
    *why = "not an LZ4 frame";
    if (n < 4 + 7 || rd32(in + 4) != 0x184D2204u) return 0;
    const uint32_t size = rd32(in);
    const unsigned flg = in[8], bd = in[9];
    *why = "an LZ4 frame with checksums or a dictionary";
    if ((flg >> 6) != 1 || flg & (0x10 | 0x04 | 0x01) || flg & 0x02) return 0;
    const size_t head = 4 + 4 + 2 + (flg & 0x08 ? 8 : 0) + 1;   /* (size, magic, FLG BD, the content size, HC) */
    const unsigned bsid = bd >> 4 & 7;
    if (n < head || bsid < 4) return 0;
    const size_t block_max = (size_t)1 << (8 + 2 * bsid);   /* (4: 64 KB, 5: 256 KB, 6: 1 MB, 7: 4 MB) */
    *why = "larger than a stage's";
    if (size > LOD_MAX_FILE) return 0;
    uint8_t *d = malloc(size ? size : 1);
    if (!d) return 0;
    size_t i = head, o = 0;
    *why = "an LZ4 frame not well formed";
    for (;;) {
        if (n - i < 4) goto bad;
        const uint32_t b = rd32(in + i), len = b & 0x7fffffffu;
        i += 4;
        if (!b) break;   /* (the end mark) */
        if (len > n - i || len > block_max) goto bad;
        if (b & 0x80000000u) {
            if (len > size - o) goto bad;
            memcpy(d + o, in + i, len), o += len;
        } else {
            const int64_t got = lz4_block(in + i, len, d, o, size);
            if (got < 0) goto bad;
            o = (size_t)got;
        }
        i += len;
    }
    if (o != size) goto bad;
    int64_t at[7];
    *why = "a stage map not of the shape known";
    for (int k = 0; k < 7; k++)
        if ((at[k] = yaml_float(d, size, lod_keys[k])) < 0 && k < 4) goto bad;   /* (the first four in every stage) */
    for (int k = 0; k < 7; k++) {
        float f = -1;
        if (at[k] >= 0) memcpy(&f, d + at[k], 4);
        if (shipped) shipped[k] = f;
        if (at[k] < 0) continue;
        f *= (float)scale;
        memcpy(d + at[k], &f, 4);
    }
    /* (the frame again: its header as the game's, then the bytes in stored blocks of at most block_max, the end mark) */
    const size_t blocks = size / block_max + 1, total = head + size + 4 * blocks + 4;
    uint8_t *f = malloc(total);
    if (!f) goto bad;
    memcpy(f, in, head);
    size_t w = head;
    for (size_t at_b = 0; at_b < size; at_b += block_max) {
        const size_t len = size - at_b < block_max ? size - at_b : block_max;
        wr32(f + w, (uint32_t)len | 0x80000000u), w += 4;
        memcpy(f + w, d + at_b, len), w += len;
    }
    wr32(f + w, 0), w += 4;
    free(d);
    *out = f;
    *why = NULL;
    return w;
bad:
    free(d);
    return 0;
}

static int ends_with(const char *s, const char *tail) {   /* (any case) */
    const size_t n = strlen(s), t = strlen(tail);
    return n >= t && !_stricmp(s + n - t, tail);
}

static SRWLOCK lod_lock = SRWLOCK_INIT;

/* nn_fs.c's OpenFile, for a read: a stage's Attr_Attr.bin.cmp, now at the host path `path`, becomes the copy with the
   distances of the Draw distance chosen, written into cache/lod/ (path changed to it). Returns 1 when it was */
int kirby_lod_redirect(const char *guest, char *path, size_t cap) {
    if (!guest || !ends_with(guest, "/Attr_Attr.bin.cmp")) return 0;
    const int level = kirby_lod_level();
    static int said = -1;
    if (level != said) {
        hos_log("kirby lod: draw distance x%d (%s)", lod_scale[level], level ? "the stages' distances raised" : "the game's");
        said = level;
    }
    if (!level) return 0;
    char game[MAX_PATH], dir[MAX_PATH], out[MAX_PATH];
    const DWORD glen = hos_game_path_a(game, MAX_PATH);
    char *slash = glen ? (strrchr(game, '\\') > strrchr(game, '/') ? strrchr(game, '\\') : strrchr(game, '/')) : NULL;
    if (!slash) return 0;
    slash[1] = 0;
    uint64_t h = 0xcbf29ce484222325ull;   /* (the copy's name: the guest path's FNV-1a and the scale) */
    for (const char *s = guest; *s; s++) h = (h ^ (uint8_t)*s) * 0x100000001b3ull;
    if (snprintf(dir, sizeof dir, "%scache/lod", game) >= (int)sizeof dir ||
        snprintf(out, sizeof out, "%s/%016llx_x%d.cmp", dir, (unsigned long long)h, lod_scale[level]) >= (int)sizeof out ||
        strlen(out) >= cap)
        return 0;
    /* (written once a run: a copy from an earlier run may be of another version's file) */
    enum { SEEN = 1024 };
    static uint64_t seen[SEEN];
    static int seen_n;
    const uint64_t key = h ^ (uint64_t)level << 60;
    AcquireSRWLockExclusive(&lod_lock);
    int done = 0;
    for (int i = 0; i < seen_n && !done; i++) done = seen[i] == key;
    if (!done) {
        HANDLE f = CreateFileA(path, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
        LARGE_INTEGER sz;
        uint8_t *in = NULL;
        DWORD got = 0;
        if (f != INVALID_HANDLE_VALUE && GetFileSizeEx(f, &sz) && sz.QuadPart > 0 && sz.QuadPart < LOD_MAX_FILE &&
            (in = malloc((size_t)sz.QuadPart)) && ReadFile(f, in, (DWORD)sz.QuadPart, &got, NULL) && got == sz.QuadPart) {
            uint8_t *copy;
            const char *why;
            float v[7];
            const size_t len = kirby_lod_rewrite(in, got, lod_scale[level], &copy, &why, v);
            if (!len) {
                static int told;
                if (!told++) hos_log("kirby lod: %s: %s, left the game's", guest, why);
            } else {
                CreateDirectoryA(dir, NULL);
                HANDLE o = CreateFileA(out, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
                DWORD put = 0;
                const int ok = o != INVALID_HANDLE_VALUE && WriteFile(o, copy, (DWORD)len, &put, NULL) && put == len;
                if (o != INVALID_HANDLE_VALUE) CloseHandle(o);
                if (ok) {
                    const int x = lod_scale[level];
                    hos_log("kirby lod: %s: characters fade at %g, drawn to %g; scenery %g, %g; the land's far cull %g "
                            "(the game's x%d)", guest, v[0] * x, v[1] * x, v[2] * x, v[3] * x, v[4] > 0 ? v[4] * x : 0, x);
                    if (seen_n < SEEN) seen[seen_n++] = key;
                    done = 1;
                } else {
                    DeleteFileA(out);
                    hos_log("kirby lod: %s could not be written, %s left the game's", out, guest);
                }
                free(copy);
            }
        }
        free(in);
        if (f != INVALID_HANDLE_VALUE) CloseHandle(f);
    }
    ReleaseSRWLockExclusive(&lod_lock);
    if (!done) return 0;
    snprintf(path, cap, "%s", out);
    return 1;
}
