/* (inhale) A frame rate of 30 at the game's own speed, and the game's speed kept under 20 frames a second (Kirby and the
   Forgotten Land, Switch 2 Edition): docs/design.md, "issue #26, a frame rate of 30".

   The game's main loop (main+0x6537e0) paces itself with a controller of its engine's, reached through the pointer to a
   pointer at main+0x2c39c68. In play its mode (+0x60) is 2, the variable step: a frame waits for +0x3c vsyncs of the
   60 Hz clock (1 as the game sets it), and its step (+0x6c, in 60ths of a second) is the vsyncs that passed since the
   last frame began, up to +0x34 (3.0 in play). So with +0x3c at 2 the game draws 30 frames a second and each one
   advances two 60ths: half the frames, the same speed. That is the whole lever: one field, the game's own 30 path.

   The ceiling is the other lever. A frame longer than +0x34 vsyncs gets no full step, so under 20 frames a second the
   game is in slow motion. With +0x34 at 6.0 a frame of up to six vsyncs gets its step, and the game keeps its speed
   down to 10 frames a second, with steps the game's makers did not allow: so it is a choice, off unless made.

   The Graphics tab's Frame rate row (gpu/vk/menu/kirby_env_rows.cpp) chooses 30, 60, 120 or Match frame rate cap, in play,
   and its Frame rate cap row the rate Match runs at: 144, 160, 165, 180, 240 or 1000 (unlocked); HOS_KIRBY_FPS=30, 60, 120
   or one of those stands over both. Over 60 the period of the game's limiter is 60/N of its own and its step is scaled by
   60/N, by lift-time hooks (nx2/kirby_fps.py, kirby_fps_period and kirby_fps_step below), and the renderer tells the host
   the rate for its pacing (gpu/vk/vk_menu.cpp kirby_fps_cap_index; host/nn_vi.c): docs/design.md, "a frame rate of 120",
   and "frame rates past 120". Its Keep speed under 20 FPS row chooses the ceiling of 6.0, in play; HOS_KIRBY_KEEP_SPEED=1 or 0
   stands over it. HOS_FPS_LOG=1 logs the presents and the game's speed every 300 presents. */
#include "hos.h"
#include "../gpu/vk/vk_api.h"   /* (HOS_OPT_KIRBY_FPS, HOS_OPT_KIRBY_KEEP_SPEED) */
#ifndef INHALE_ENV_H
#include "../gpu/vk/compat/inhale_env.h"
#endif
#include <string.h>

int kirby_wide_ok(void);                /* kirby_wide.c: the lifted main is this game's build */
int rx_option(int id, int otherwise);   /* rx_backend.c */

#define KIRBY_FPS_HOLDER 0x82c39c68ULL

/* The controller, once the game has made it: 0 before that (the holder is in main's zeroed data), and for any other
   main. It is the main loop's own object, so it lives as long as the game runs */
static uint64_t kirby_fps_controller(void) {
    if (!kirby_wide_ok()) return 0;
    const uint64_t holder = G64(KIRBY_FPS_HOLDER);
    return holder ? G64(holder) : 0;
}

/* Holds the controller at two vsyncs a frame while want30, and gives the game's one back after. Only the state seen in
   play is touched: the variable step mode, one vsync a frame, a step that may reach 2. Anything else is left and said
   once. At 60 from the start nothing is ever written. The game writes its 1 again when it comes back to the mode (seen
   twice in a start), so this runs every present. */
void kirby_fps_apply(int want30) {
    static int held, said;
    if (!want30 && !held) return;
    const uint64_t o = kirby_fps_controller();
    if (!o || G32(o + 0x60) != 2) return;   /* (a load's fixed step modes do not read +0x3c: nothing to do there) */
    const uint32_t vsyncs = G32(o + 0x3c);
    if (!want30) {
        if (vsyncs == 2) G32(o + 0x3c) = 1;
        held = 0;
        return;
    }
    float top;
    memcpy(&top, GP(o + 0x34), 4);
    if (vsyncs == 1 && top >= 2.0f) {
        G32(o + 0x3c) = 2;
        held = 1;
    } else if (vsyncs != 2 && !said) {
        said = 1;
        hos_log("kirby fps: the controller is not as known (vsyncs a frame %u, step up to %.2f): left at the game's",
                vsyncs, top);
    }
}

/* The rates the Frame rate cap row offers under Match frame rate cap (HOS_OPT_KIRBY_FPS_CAP, its index); 1000 is the
   host's uncapped pacing (host/nn_vi.c FPS_UNCAPPED). vk_menu.cpp kirby_fps_rate keeps the same list */
static const int kirby_fps_caps[] = {144, 160, 165, 180, 240, 1000};
enum { KIRBY_FPS_CAPS = sizeof kirby_fps_caps / sizeof kirby_fps_caps[0] };

/* The choice, a frame rate: HOS_KIRBY_FPS=30, 60, 120 or a rate of the cap row's over the menu's rows (any other value of
   the variable is no choice; any other value of a row is 60, or the cap row's first) */
int kirby_fps_choice(void) {
    static int env = -1;
    if (env < 0) env = env_int("HOS_KIRBY_FPS", 0);
    if (env == 30 || env == 60 || env == 120) return env;
    for (int i = 0; i < KIRBY_FPS_CAPS; i++)
        if (env == kirby_fps_caps[i]) return env;
    const int row = rx_option(HOS_OPT_KIRBY_FPS, 0);
    if (row == 3) {   /* (the row: 0 60, 1 30, 2 120, 3 Match frame rate cap) */
        const int cap = rx_option(HOS_OPT_KIRBY_FPS_CAP, 0);
        return kirby_fps_caps[cap >= 0 && cap < KIRBY_FPS_CAPS ? cap : 0];
    }
    return row == 1 ? 30 : row == 2 ? 120 : 60;
}
int kirby_fps_want30(void) { return kirby_fps_choice() == 30; }

/* Over 60: the rate this present's frames run at, 0 at the game's own, decided once a present (kirby_fps_presented) so the
   period and the step of a frame agree. Only for this game's build */
static volatile int kirby_fps_rate;
#define KIRBY_FPS_PERIOD_NS 16666666LL   /* (the game's: mov/movk of 0xfe502a, nx2/kirby_fps.py) */

/* The frame period the game's limiter and step count in (nx2/kirby_fps.py, C after each of its twelve constants): the
   game's value, or 60/N of it at a rate N over 60 while the controller is in the variable step mode (the fixed step modes
   of the opening movie and the loads keep 60). `game` is the constant as the game built it, the period or its negative;
   any other value is given back as it is. At 120 it is the half, 8,333,333; at 144 6,944,444, short of 1/144 s by a
   third of a nanosecond (the game's own period is short of 1/60 s by two thirds) */
uint64_t kirby_fps_period(uint64_t controller, uint64_t game) {
    const int64_t g = (int64_t)game;
    const int rate = kirby_fps_rate;
    if (rate <= 60 || (g != KIRBY_FPS_PERIOD_NS && g != -KIRBY_FPS_PERIOD_NS)) return game;
    if (!controller || G32(controller + 0x60) != 2) return game;
    return (uint64_t)(g * 60 / rate);
}

/* The variable step mode's step (nx2/kirby_fps.py, C after its scvtf at main+0x659374): the periods since the last
   frame began, at least 1. At a rate N they are Nths, and the game's readers take the step in 60ths: scaled by 60/N, so
   a frame of one 120th steps 0.5, of one 144th 0.4167, and the game keeps its speed. The game averages the steps and
   holds them to its ceiling (+0x34, in 60ths) after this, so the ceiling keeps its meaning at any rate. `s0` is the
   register's low word, a float */
void kirby_fps_step(uint64_t controller, void *s0) {
    const int rate = kirby_fps_rate;
    if (rate <= 60 || !controller || G32(controller + 0x60) != 2) return;
    float step;
    memcpy(&step, s0, 4);
    step *= 60.0f / (float)rate;
    memcpy(s0, &step, 4);
}


/* The ceiling the Keep speed row holds: six vsyncs, so 10 frames a second. 4.0 would stop at 15, above the 14.5 an Intel
   UHD 620 makes at 720 lines; 8.0 kept the speed at 9.6 too, a larger step for a frame rate nobody plays at */
#define KIRBY_FPS_TOP 6.0f

/* Holds the step's ceiling at KIRBY_FPS_TOP while want, and gives the game's 3.0 back after. Only the state seen in
   play is touched: the variable step mode and a ceiling of the game's 3.0. Any other ceiling is left and said once. Off
   from the start nothing is ever read or written. The game may write its 3.0 again, so this runs every present. */
void kirby_fps_keep_speed(int want) {
    static const float game = 3.0f, kept = KIRBY_FPS_TOP;
    static int held, said;
    if (!want && !held) return;
    const uint64_t o = kirby_fps_controller();
    if (!o || G32(o + 0x60) != 2) return;   /* (the fixed step modes do not read +0x34) */
    float top;
    memcpy(&top, GP(o + 0x34), 4);
    if (!want) {
        if (top == kept) memcpy(GP(o + 0x34), &game, 4);
        held = 0;
        return;
    }
    if (top == game) {
        memcpy(GP(o + 0x34), &kept, 4);
        held = 1;
    } else if (top != kept && !said) {
        said = 1;
        hos_log("kirby fps: the step's ceiling is not the game's 3 (%.2f): left at that", top);
    }
}

/* The choice: HOS_KIRBY_KEEP_SPEED=1 or 0 over the menu's row (any other value is no choice) */
int kirby_fps_want_speed(void) {
    static int env, read;
    if (!read) env = env_int("HOS_KIRBY_KEEP_SPEED", -1), read = 1;
    return env == 1 || (env != 0 && rx_option(HOS_OPT_KIRBY_KEEP_SPEED, 0) != 0);
}

/* HOS_FPS_LOG=1: every 300 presents, the controller's state, the presents a second and the game's speed (the steps a
   second over 60: 1.000 is the game's own speed whatever the frame rate) */
static void kirby_fps_log(void) {
    static long long n, since;
    static double steps;
    const uint64_t o = kirby_fps_controller();
    if (!o) return;
    const uint32_t mode = G32(o + 0x60);
    float step, top;
    memcpy(&step, GP(o + 0x6c), 4);
    memcpy(&top, GP(o + 0x34), 4);
    steps += mode == 2 ? step : (float)G32(o + (mode ? 0x28 : 0x14));
    const long long now = hos_now_ns();
    if (!since) since = now;
    if (++n % 300) return;
    const double s = (double)(now - since) / 1e9;
    hos_log("kirby fps: mode %u, vsyncs a frame %u, step %.3f (up to %.2f), %.1f presents a second, game speed %.3f", mode,
            G32(o + 0x3c), step, top, 300 / s, steps / 60 / s);
    since = now, steps = 0;
}

/* Once a presented frame (host/nn_vi.c hos_vi_native_presented) */
void kirby_fps_presented(void) {
    static int log = -1;
    if (log < 0) log = env_on("HOS_FPS_LOG");
    kirby_fps_keep_speed(kirby_fps_want_speed());
    {
        const int choice = kirby_fps_choice();
        kirby_fps_apply(choice == 30);
        kirby_fps_rate = choice > 60 && kirby_wide_ok() ? choice : 0;
    }
    if (log) kirby_fps_log();
}
