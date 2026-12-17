/* (inhale) Full detail models: every model drawn with its full mesh at any distance (Kirby and the Forgotten Land, Switch
   2 Edition): docs/design.md, "Full detail models", and nx2/kirby_lod_model.py.

   Most of the game's models carry a second, coarser mesh of each part (about half the triangles), which the game draws
   when the model is far off, so a model changes shape as the camera nears it. nx2/kirby_lod_model.py puts C after the two
   places that choose the mesh (a shape's draw and the instanced draw) that reads kirby_lod_model_full and at 1 draws mesh
   0, the full one. The Graphics tab's Full detail models row chooses, in play; HOS_KIRBY_LOD_MODEL=0 or 1 stands over it.
   HOS_KIRBY_LOD_MODEL_LOG=1 logs, every 300 presents, how many draws a frame the game gave the coarser mesh, at each
   place. */
#include "hos.h"
#include "../gpu/vk/vk_api.h"   /* (HOS_OPT_KIRBY_FULL_LOD) */
#ifndef INHALE_ENV_H
#include "../gpu/vk/compat/inhale_env.h"
#endif

int rx_option(int id, int otherwise);   /* rx_backend.c */

/* Read by the lifted mesh choices (nx2/kirby_lod_model.py) at each draw: the choice of this present */
int kirby_lod_model_full;
/* 1 while HOS_KIRBY_LOD_MODEL_LOG counts (the lifted choices call kirby_lod_model_level only then) */
int kirby_lod_model_log_on;

static unsigned long long kirby_lod_model_draws[2], kirby_lod_model_coarse[2];

/* A choice's mesh as the game made it, at site 0 (a shape's draw) or 1 (the instanced draw), counted while the log is on */
void kirby_lod_model_level(int site, uint32_t mesh) {
    site = site ? 1 : 0;
    kirby_lod_model_draws[site]++;
    if (mesh) kirby_lod_model_coarse[site]++;
}

/* The choice: HOS_KIRBY_LOD_MODEL=0 or 1 over the menu's row (any other value is no choice) */
int kirby_lod_model_want(void) {
    static int env = -2;
    if (env == -2) env = env_int("HOS_KIRBY_LOD_MODEL", -1);
    if (env == 0 || env == 1) return env;
    return rx_option(HOS_OPT_KIRBY_FULL_LOD, 0) == 1;
}

/* Once a presented frame (host/kirby_fps.c kirby_fps_presented) */
void kirby_lod_model_presented(void) {
    static int log = -1, last = -1;
    static long long n;
    if (log < 0) log = kirby_lod_model_log_on = env_on("HOS_KIRBY_LOD_MODEL_LOG");
    kirby_lod_model_full = kirby_lod_model_want();
    if (kirby_lod_model_full != last) {
        if (last >= 0 || kirby_lod_model_full)
            hos_log("kirby lod model: %s", kirby_lod_model_full ? "full detail models at every distance" : "the game's");
        last = kirby_lod_model_full;
    }
    if (!log || ++n % 300) return;
    const unsigned long long *d = kirby_lod_model_draws, *k = kirby_lod_model_coarse;
    hos_log("kirby lod model: full %d, a frame: shape draws %.1f (the game's coarse %.1f), instanced %.1f (coarse %.1f)",
            kirby_lod_model_full, d[0] / 300.0, k[0] / 300.0, d[1] / 300.0, k[1] / 300.0);
    for (int i = 0; i < 2; i++) kirby_lod_model_draws[i] = kirby_lod_model_coarse[i] = 0;
}
