/* (inhale) The engine's callbacks at this fork's game's hook sites (game/mods/kirby/sites.toml), each on from the start:
   the core installs them as the host's C (game/crates/game-core/src/kirby.rs). The sites have a place only in that
   build, so another build never reaches them. */
#include "game_host.h"   /* (what the host gives the game side, and Ctx) */
#include <string.h>

void kirby_wide_aspect(uint64_t *v);   /* (host/kirby_wide.c) */
void kirby_wide_ui(uint64_t *r0, uint64_t *r1);

/* ---- far objects at the frame rate: the first two distance steps skipped (docs/design.md, "far objects at 30 and 15
   updates a second") */
/* (allow: the level 1 branch of an object past the first step is never taken) */
extern int kirby_far_reach;   /* (host/kirby_far.c: 0 game's, 1 middle distance, 2 all distances) */

/* ---- far objects at the frame rate: the first two distance steps skipped (docs/design.md, "far objects at 30 and 15
   updates a second") */
/* (allow: the level 1 branch of an object past the first step is never taken when distant animation is on) */
int kirby_site_far_never(Ctx *A64_NOESC c) {
    (void)c;
    return kirby_far_reach == 0 ? 1 : 0;
}

/* (branch: the near object's branch, and the one of an object not past the second step, taken when distant animation is on) */
int kirby_site_far_always(Ctx *A64_NOESC c) {
    (void)c;
    return kirby_far_reach >= 1 ? 1 : 0;
}

/* ---- the cameras at the screen's ratio: the aspect in s9, s8, s0 or s1 */
int kirby_site_wide_s9(Ctx *A64_NOESC c) {
    kirby_wide_aspect(c->vreg[9]);
    return 0;
}

int kirby_site_wide_s8(Ctx *A64_NOESC c) {
    kirby_wide_aspect(c->vreg[8]);
    return 0;
}

int kirby_site_wide_s0(Ctx *A64_NOESC c) {
    kirby_wide_aspect(c->vreg[0]);
    return 0;
}

int kirby_site_wide_s1(Ctx *A64_NOESC c) {
    kirby_wide_aspect(c->vreg[1]);
    return 0;
}

/* ---- the HUD and menus at their 16:9 shape: a 2D layer's projection as rows, v0 the first, v1 the second */
int kirby_site_wide_ui(Ctx *A64_NOESC c) {
    kirby_wide_ui(c->vreg[0], c->vreg[1]);
    return 0;
}

/* ---- the 2D effects at their 16:9 shape: the projection's first two rows out of the script's block at x1 (by columns:
   row 0 is every fourth word from +0, row 1 from +4), through kirby_wide_ui, and the words it changed stored back. The
   script writes the block again each frame, so a projection is changed once */
int kirby_site_wide_effects(Ctx *A64_NOESC c) {
    uint32_t m[2][4], o[2][4];
    uint64_t r[2][2];
    for (int i = 0; i < 8; i++) m[i & 1][i >> 1] = (uint32_t)recomp_load32(c, c->x[1] + 16 * (uint64_t)(i >> 1) + 4 * (uint64_t)(i & 1));
    memcpy(o, m, sizeof m);
    memcpy(r, m, sizeof m);
    kirby_wide_ui(r[0], r[1]);
    memcpy(m, r, sizeof m);
    for (int i = 0; i < 8; i++)
        if (m[i & 1][i >> 1] != o[i & 1][i >> 1])
            recomp_store32(c, c->x[1] + 16 * (uint64_t)(i >> 1) + 4 * (uint64_t)(i & 1), m[i & 1][i >> 1]);
    return 0;
}

/* ---- frame rates past 60 (host/kirby_fps.c) ---- */
uint64_t kirby_fps_period(uint64_t controller, uint64_t game);
void kirby_fps_step(uint64_t controller, void *s0);
int kirby_site_fps_x0(Ctx *A64_NOESC c) { c->x[0] = kirby_fps_period(c->x[19], c->x[0]); return 0; }
int kirby_site_fps_x8(Ctx *A64_NOESC c) { c->x[8] = kirby_fps_period(c->x[19], c->x[8]); return 0; }
int kirby_site_fps_x10(Ctx *A64_NOESC c) { c->x[10] = kirby_fps_period(c->x[19], c->x[10]); return 0; }
int kirby_site_fps_step(Ctx *A64_NOESC c) { kirby_fps_step(c->x[19], c->vreg[0]); return 0; }

/* ---- full detail models (host/kirby_lod_model.c) ---- */
extern int kirby_lod_model_full, kirby_lod_model_log_on;
void kirby_lod_model_level(int site, uint32_t mesh);
int kirby_site_lod_shape(Ctx *A64_NOESC c) {
    if (kirby_lod_model_log_on) kirby_lod_model_level(0, (uint32_t)c->x[10]);
    if (kirby_lod_model_full) c->x[10] = 0;
    return 0;
}
int kirby_site_lod_instanced(Ctx *A64_NOESC c) {
    if (kirby_lod_model_log_on) kirby_lod_model_level(1, (uint32_t)c->x[8]);
    if (kirby_lod_model_full) c->x[8] = 0;
    return 0;
}
