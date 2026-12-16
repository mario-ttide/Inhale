/* (inhale) Distant animation: how far from the camera animated objects update every frame (Kirby and the Forgotten
   Land, Switch 2 Edition): docs/design.md, "Distant animation, a choice in play", and nx2/kirby_far.py.

   The game sorts each animated object every frame into an update level by its distance to the camera: level 1 updates
   every second frame, level 2 every fourth (the time of the frames skipped is added at the next update), level 3 holds
   the animation still (the flag at +0x19a7: the next update is skipped and its time dropped, main+0x646500).
   nx2/kirby_far.py puts C after each of the sort's distance compares that reads kirby_far_reach and, at or past the
   compare's reach, clears N: the game then takes its own branch for "not past this step". So

     0  the game's: past the first step at 30, past the second at 15, past the third the animation stands still
     1  the first two steps at the frame rate, the third the game's (the build's choice since 2026-11-17, the default)
     2  every step at the frame rate (as the Switch 2 build's "60fps - Full" patch, 1.1.0, with the first two steps)

   An object whose bounding sphere is outside the view keeps the game's level in all three (the sort's visibility
   test is not changed). The Graphics tab's Distant animation row chooses, in play; HOS_KIRBY_FAR=0, 1 or 2 stands over
   it. HOS_KIRBY_FAR_LOG=1 logs, every 300 presents, how many objects each level held a frame. */
#include "hos.h"
#include "../gpu/vk/vk_api.h"   /* (HOS_OPT_KIRBY_FAR) */
#ifndef INHALE_ENV_H
#include "../gpu/vk/compat/inhale_env.h"
#endif

int rx_option(int id, int otherwise);   /* rx_backend.c */

/* Read by the lifted sort (nx2/kirby_far.py) at each compare: the choice of this present */
int kirby_far_reach = 1;
/* 1 while HOS_KIRBY_FAR_LOG counts the levels (the lifted dispatch calls kirby_far_level only then) */
int kirby_far_log_on;

static unsigned long long kirby_far_levels[5];

/* An object's level as the dispatch stores it (main+0x8e2314), counted while the log is on */
void kirby_far_level(uint32_t level) {
    kirby_far_levels[level < 5 ? level : 4]++;
}

/* The choice: HOS_KIRBY_FAR=0, 1 or 2 over the menu's row (any other value is no choice) */
int kirby_far_want(void) {
    static int env = -2;
    if (env == -2) env = env_int("HOS_KIRBY_FAR", -1);
    if (env >= 0 && env <= 2) return env;
    const int row = rx_option(HOS_OPT_KIRBY_FAR, 1);
    return row >= 0 && row <= 2 ? row : 1;
}

/* Once a presented frame (host/kirby_fps.c kirby_fps_presented) */
void kirby_far_presented(void) {
    static int log = -1, last = -1;
    static long long n;
    if (log < 0) log = kirby_far_log_on = env_on("HOS_KIRBY_FAR_LOG");
    kirby_far_reach = kirby_far_want();
    if (kirby_far_reach != last) {
        if (last >= 0 || kirby_far_reach != 1)
            hos_log("kirby far: distant animation %d (%s)", kirby_far_reach,
                    kirby_far_reach == 0 ? "the game's" : kirby_far_reach == 1 ? "middle distance" : "all distances");
        last = kirby_far_reach;
    }
    if (!log || ++n % 300) return;
    const unsigned long long *l = kirby_far_levels;
    hos_log("kirby far: reach %d, objects a frame at level 0 %.1f, 1 %.1f, 2 %.1f, 3 %.1f, 4 %.1f", kirby_far_reach,
            l[0] / 300.0, l[1] / 300.0, l[2] / 300.0, l[3] / 300.0, l[4] / 300.0);
    for (int i = 0; i < 5; i++) kirby_far_levels[i] = 0;
}
