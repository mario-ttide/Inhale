/* (inhale) 5.1 from the game's own surround mix (Kirby and the Forgotten Land, Switch 2 Edition): docs/design.md,
   "5.1 from the game's own mix" and "the centre and LFE channels", and nx2/kirby_surround.py.

   The game's sound engine (nn::atk2) runs in its surround output mode (2, at the engine's +0xe0: the singleton at
   main+0x2c39398) and mixes every voice into six channels in atk's order, FL FR RL RR FC LFE, on each of its effect
   buses (a sub mix of 4 x 6 buffers) and in its final mix (6 buffers). What made it play stereo is its route from the
   buses to the final mix (main+0x58ab50): it folds the rear pair into the front pair at 0.7071 and sends nothing to
   the final mix's channels 2 to 5, and its device sink takes only the final mix's buffers 0 and 1.

   With 5.1 speakers (the Audio tab's Speaker layout, or Auto on a 5.1 device, or HOS_AUDIO_CHANNELS=6: the host's
   au_speakers), the lift-time hook gives that route the bus's own volume for every channel (the one the engine
   computed and would use for a front channel), and the device sink takes the six buffers in the device's order
   (FL FR FC LFE RL RR: final mix buffers 0 1 4 5 2 3). With stereo the game's fold stays, as it was made.

   The centre and LFE. The engine's mix of a voice (CalcMixVolume, main+0x583ce0) pans it over the four corners and
   writes 0 to the centre and the LFE in its pan mode (main+0x583ffc). Two more hooks place it on the three front
   speakers instead and give it an LFE send (kirby_surround_mix_a, kirby_surround_mix_b, kirby_surround_place):

     - the front pair's two volumes say where the sound is (their angle) and how loud it is in front (their power).
       It is panned again over FL, FC and FR with the same power: a sound in the middle (the player's own, the menus',
       one straight ahead) comes from the centre speaker, one half way to the left from FL and FC, one at the side
       from FL alone, so the music and the ambience, panned hard left and right, stay where they were.
       HOS_KIRBY_CENTRE=0..100 (100 unless set) blends between the game's phantom centre (0) and this (100).
     - a sound of one channel (a sound effect: the music and the ambience are sounds of two) sends its volume, all four
       corners' power, to the LFE at HOS_KIRBY_LFE percent (50 unless set; 0: no LFE). The LFE channel is low passed
       at 120 Hz on its way to the device (kirby_surround_lfe), so only what a sound has below that reaches it: the
       thumps, the stomps and the explosions, and nothing of a sound with no bass.
     - the rear pair is the game's, and so are the effect buses' sends: only the dry bus (the matrix's first six
       entries) is changed, so the game's own effects get what they always got. A voice the engine mixes by explicit
       volumes (its other mode) is not changed. */
#include "hos.h"
#include <math.h>
#include <stdlib.h>
#include <string.h>

int kirby_wide_ok(void);         /* kirby_wide.c: the lifted main is this game's build */
int hos_audio_speakers(void);    /* nn_audio.c: the game's speakers, 2 or 6, chosen once at the start */

#define KIRBY_SOUND_ENGINE 0x82c39398ULL   /* the engine's singleton (main+0x2c39398) */

/* 1 when the game mixes for 5.1: read by the lifted route (nx2/kirby_surround.py) and the device sink (nn_audio.c) */
int kirby_surround_on(void) {
    static volatile int on = -1;
    if (on < 0) on = kirby_wide_ok() && hos_audio_speakers() == 6;
    return on;
}

static int kirby_surround_wide;   /* the game's sink was made six: the LFE channel is the game's own */

/* The device sink the game adds (its two inputs, 0 and 1, of a six-buffer final mix) as six, in the device's channel
   order, when the game mixes for 5.1. n and in: the sink's inputs as the game gave them; buffers: its final mix's */
void kirby_surround_sink(int *n, int8_t *in, int buffers) {
    static const int8_t device_order[6] = {0, 1, 4, 5, 2, 3};   /* FL FR FC LFE RL RR from atk's FL FR RL RR FC LFE */
    if (*n != 2 || in[0] != 0 || in[1] != 1 || buffers < 6 || !kirby_surround_on()) return;
    for (int k = 0; k < 6; k++) in[k] = device_order[k];
    *n = 6;
    kirby_surround_wide = 1;
    hos_log("audio: the game's own 5.1 mix to the device (its final mix's six buffers; nx2/kirby_surround.py)");
}

/* A percentage from the environment, 0..100; def when unset or not a number */
static int kirby_surround_percent(const char *name, int def) {
    const char *v = getenv(name);
    if (!v || !*v) return def;
    char *end;
    const long n = strtol(v, &end, 10);
    if (end == v) return def;
    return n < 0 ? 0 : n > 100 ? 100 : (int)n;
}

/* One source channel's dry volumes, the engine's four corners in (FL FR RL RR), as FL FR FC LFE out (the rear pair is
   kept). centre: 0..1, how far towards the three-speaker front; lfe: the LFE send; mono: a sound of one channel */
void kirby_surround_place(const float in[4], int mono, float centre, float lfe, float out[4]) {
    const float fl = in[0] > 0 ? in[0] : 0, fr = in[1] > 0 ? in[1] : 0;
    const float power = fl * fl + fr * fr;
    out[0] = in[0], out[1] = in[1], out[2] = 0;
    if (power > 0 && centre > 0) {
        const float a = sqrtf(power), half_pi = 1.57079633f;
        const float x = atan2f(fr, fl) / (half_pi * 0.5f) - 1.0f;   /* -1 left, 0 the middle, 1 right */
        float l3, c3, r3;
        if (x <= 0) {
            const float t = (x + 1.0f) * half_pi;
            l3 = a * cosf(t), c3 = a * sinf(t), r3 = 0;
        } else {
            const float t = x * half_pi;
            l3 = 0, c3 = a * cosf(t), r3 = a * sinf(t);
        }
        float l = (1 - centre) * fl + centre * l3, r = (1 - centre) * fr + centre * r3, c = centre * c3;
        const float n = sqrtf(l * l + r * r + c * c);
        const float s = n > 0 ? a / n : 0;   /* (the front's power as the game's) */
        out[0] = l * s, out[1] = r * s, out[2] = c * s;
    }
    out[3] = mono ? lfe * sqrtf(in[0] * in[0] + in[1] * in[1] + in[2] * in[2] + in[3] * in[3]) : 0;
}

/* Hook A's answer for hook B, on the thread that mixes (the engine's sound thread) */
static __thread struct { int on; float was[2], now[4]; } kirby_mix_pending;

static float kirby_sreg(const uint64_t v[2]) {
    const uint32_t b = (uint32_t)v[0];
    float f;
    memcpy(&f, &b, 4);
    return f;
}

/* Hook A, in CalcMixVolume's pan mode once it has the four corners (main+0x58400c): s14 FL, s11 FR, s13 RL, s12 RR.
   voice: the engine's voice (+0x174: its sound's channels); param: its output parameters (+0x38 pan, +0x3c span);
   ch: the source channel; mode: the device's output mode; layout: the engine's +0xe4 for it (2: surround kept) */
void kirby_surround_mix_a(uint64_t voice, uint64_t param, uint32_t ch, uint32_t mode, uint32_t layout,
                          uint64_t (*v)[2]) {
    static int centre = -1, lfe = -1, log_on = -1, logged;
    kirby_mix_pending.on = 0;
    if (mode != 2 || layout != 2 || !kirby_surround_wide || *(uint8_t *)GP(KIRBY_SOUND_ENGINE + 0x712)) return;
    if (centre < 0) {
        centre = kirby_surround_percent("HOS_KIRBY_CENTRE", 100);
        lfe = kirby_surround_percent("HOS_KIRBY_LFE", 50);
        log_on = getenv("HOS_KIRBY_SURROUND_LOG") && *getenv("HOS_KIRBY_SURROUND_LOG") == '1';
    }
    const float in[4] = {kirby_sreg(v[14]), kirby_sreg(v[11]), kirby_sreg(v[13]), kirby_sreg(v[12])};
    const int channels = (int)G32(voice + 0x174);
    float out[4];
    kirby_surround_place(in, channels == 1, centre / 100.0f, lfe / 100.0f, out);
    kirby_mix_pending.was[0] = in[0], kirby_mix_pending.was[1] = in[1];
    memcpy(kirby_mix_pending.now, out, sizeof out);
    kirby_mix_pending.on = 1;
    if (log_on && logged < 400) {
        logged++;
        float pan, span;
        memcpy(&pan, GP(param + 0x38), 4);
        memcpy(&span, GP(param + 0x3c), 4);
        hos_log("kirby surround: %d channels, ch %u, pan %.2f span %.2f: FL %.3f FR %.3f RL %.3f RR %.3f -> "
                "FL %.3f FR %.3f FC %.3f LFE %.3f", channels, ch, pan, span, in[0], in[1], in[2], in[3], out[0], out[1],
                out[2], out[3]);
    }
}

/* Hook B, as CalcMixVolume returns (main+0x5841d8): the dry bus's entries of the matrix it filled (matrix: x19, atk's
   FL FR RL RR FC LFE first) take hook A's volumes, unless the engine filled them otherwise (its bus overrides) */
void kirby_surround_mix_b(uint64_t matrix) {
    if (!kirby_mix_pending.on) return;
    kirby_mix_pending.on = 0;
    float *m = (float *)GP(matrix);
    if (m[0] != kirby_mix_pending.was[0] || m[1] != kirby_mix_pending.was[1] || m[4] != 0 || m[5] != 0) return;
    m[0] = kirby_mix_pending.now[0], m[1] = kirby_mix_pending.now[1];
    m[4] = kirby_mix_pending.now[2], m[5] = kirby_mix_pending.now[3];
}

/* The LFE channel (the device's fourth) low passed at 120 Hz, 4th-order Butterworth (two biquads), while the game's own
   six channels play: called by nn_audio.c's render_frame for each frame of n samples. Mixer thread only */
void kirby_surround_lfe(float *s, int n) {
    static float b[2][3], a[2][2], z[2][2];
    static int ready;
    if (!kirby_surround_wide) return;
    if (!ready) {
        static const float q[2] = {0.54119610f, 1.30656296f};
        const float w0 = 2.0f * 3.14159265f * 120.0f / 48000.0f, cw = cosf(w0), sw = sinf(w0);
        for (int k = 0; k < 2; k++) {
            const float alpha = sw / (2.0f * q[k]), a0 = 1.0f + alpha;
            b[k][0] = b[k][2] = (1.0f - cw) * 0.5f / a0;
            b[k][1] = (1.0f - cw) / a0;
            a[k][0] = -2.0f * cw / a0;
            a[k][1] = (1.0f - alpha) / a0;
        }
        ready = 1;
    }
    for (int k = 0; k < 2; k++)
        for (int i = 0; i < n; i++) {
            const float x = s[i], y = b[k][0] * x + z[k][0];
            z[k][0] = b[k][1] * x - a[k][0] * y + z[k][1];
            z[k][1] = b[k][2] * x - a[k][1] * y;
            s[i] = y;
        }
    if (!isfinite(z[0][0]) || !isfinite(z[1][0])) memset(z, 0, sizeof z);
}
