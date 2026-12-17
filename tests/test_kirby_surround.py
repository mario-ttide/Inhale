"""Game-free test of 5.1 from the game's own surround mix: host/kirby_surround.c and nx2/kirby_surround.py.

host/kirby_surround.c (all of it after its includes) is compiled with stand-ins for the build check, the host's
speakers and the guest's memory:

  - with 5.1 speakers, this game's device sink (two inputs, 0 and 1, of a six-buffer final mix) becomes six inputs in
    the device's order, FL FR FC LFE RL RR from atk's FL FR RL RR FC LFE: 0 1 4 5 2 3, said once in the log;
  - with stereo speakers, another build, a final mix of two buffers, or a sink not the game's {0, 1}: left as it is;
  - kirby_surround_on asks the speakers once (the lifted route calls it for every bus channel);
  - kirby_surround_place: a sound in the middle comes from the centre alone, one hard left or right stays there, one
    between goes to the centre and its side, the front's power is the game's, the rear pair is kept, centre 0 changes
    nothing; the LFE send is the four corners' power times the send, for a sound of one channel only;
  - hooks A and B: the dry bus's entries (FL FR FC LFE of the matrix's first six) take A's answer, the other buses
    stay; nothing without the six-input sink, in another output mode or layout, or when the engine filled the
    entries otherwise (B sees other front values); B without A does nothing; HOS_KIRBY_CENTRE and HOS_KIRBY_LFE;
  - kirby_surround_lfe passes 40 Hz and takes 1 kHz down by more than 60 dB, and only once the sink is the game's six.

And the source around it: nn_audio.c's AddDeviceSink hands its sink to kirby_surround_sink before logging it, and
exposes the speakers (hos_audio_speakers); render_frame low passes the LFE after the centre spread and before the
limiter; au_out_channels opens a six-input sink 5.1; nx2/kirby_surround.py hooks three sites (the route after
main+0x58ab9c, setting s0 from s8; hook A after main+0x58400c; hook B after main+0x5841d8) with the words around them
checked, and is installed by nx2/lift.py.

    python -I -B tests/test_kirby_surround.py [--cc clang]
"""
import argparse
import os
import subprocess
import sys
import tempfile
from pathlib import Path

RUN_ALL_ARGS = ["--cc", "{cc}"]

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(Path(__file__).resolve().parent))   # (python -I leaves the check's own folder off the path)
sys.path.insert(0, str(ROOT / "nx2"))
from srccut import block   # noqa: E402

FIXTURE = r'''
#include <math.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int logs, asked, wide = 1, speakers = 6;
static uint8_t mem[0x1000];   /* (the guest: the engine's +0x712 at 0xaaa, a voice at 0x100, its parameters at 0x400,
                                 its matrix at 0x800) */
#define GP(a) ((void *)(mem + ((uint64_t)(a) & 0xfff)))
#define G32(a) (*(uint32_t *)GP(a))
static void hos_log(const char *fmt, ...) { va_list ap; va_start(ap, fmt); vprintf(fmt, ap); va_end(ap); printf("\n"); logs++; }
static int kirby_wide_ok(void) { return wide; }
static int hos_audio_speakers(void) { asked++; return speakers; }
@SOURCE@
#define CHECK(x) do { if (!(x)) { printf("FAIL line %d: %s\n", __LINE__, #x); return 1; } } while (0)
#define NEAR(a, b) (fabsf((a) - (b)) < 1e-4f)

static int sink(int n, int a, int b, int buffers, int8_t out[8]) {
    int8_t in[8] = {(int8_t)a, (int8_t)b, 0, 0, 0, 0, 0, 0};
    kirby_surround_sink(&n, in, buffers);
    memcpy(out, in, 8);
    return n;
}
static uint64_t regs[32][2];
static void sreg(int n, float f) { uint32_t b; memcpy(&b, &f, 4); regs[n][0] = b; regs[n][1] = 0; }
static float *matrix(void) { return (float *)GP(0x800); }
/* one call of the engine's mix as the hooks see it: corners in, the matrix filled as the engine does (each bus the
   same, FC and LFE 0), hook B; channels: the voice's sound's */
static void mix(float fl, float fr, float rl, float rr, int channels, uint32_t mode, uint32_t layout, int a) {
    G32(0x100 + 0x174) = (uint32_t)channels;
    sreg(14, fl), sreg(11, fr), sreg(13, rl), sreg(12, rr);
    if (a) kirby_surround_mix_a(0x100, 0x400, 0, mode, layout, regs);
    for (int bus = 0; bus < 4; bus++) {
        float *m = matrix() + bus * 6;
        m[0] = fl, m[1] = fr, m[2] = rl, m[3] = rr, m[4] = 0, m[5] = 0;
    }
    kirby_surround_mix_b(0x800);
}
static float sine_out(float hz) {   /* the peak of the last 4800 samples of a 1 s sine through the LFE filter */
    static float s[240];
    float peak = 0;
    for (int f = 0; f < 200; f++) {
        for (int i = 0; i < 240; i++) s[i] = sinf(2.0f * 3.14159265f * hz * (float)(f * 240 + i) / 48000.0f);
        kirby_surround_lfe(s, 240);
        if (f >= 180) for (int i = 0; i < 240; i++) peak = fmaxf(peak, fabsf(s[i]));
    }
    return peak;
}
int main(int argc, char **argv) {
    int8_t in[8];
    const int8_t six[6] = {0, 1, 4, 5, 2, 3};
    const char *c = argc > 1 ? argv[1] : "";
    if (!strcmp(c, "stereo")) {
        speakers = 2;
        CHECK(!kirby_surround_on() && sink(2, 0, 1, 6, in) == 2 && in[0] == 0 && in[1] == 1 && in[2] == 0 && !logs);
        mix(0.7f, 0.7f, 0, 0, 1, 2, 2, 1);
        CHECK(matrix()[4] == 0 && matrix()[0] == 0.7f);   /* (no six-input sink: the game's) */
        CHECK(sine_out(1000) > 0.9f);                     /* (and the LFE channel untouched) */
        return 0;
    }
    if (!strcmp(c, "other-build")) {
        wide = 0;
        CHECK(!kirby_surround_on() && sink(2, 0, 1, 6, in) == 2 && !logs);
        return 0;
    }
    if (!strcmp(c, "place")) {
        float o[4];
        const float half = 0.70710678f;
        kirby_surround_place((const float[4]){half, half, 0.3f, 0.3f}, 1, 1, 0.5f, o);   /* the middle */
        CHECK(NEAR(o[0], 0) && NEAR(o[1], 0) && NEAR(o[2], 1) && NEAR(o[3], 0.5f * sqrtf(1 + 0.18f)));
        kirby_surround_place((const float[4]){0.8f, 0, 0, 0}, 0, 1, 0.5f, o);            /* hard left, two channels */
        CHECK(NEAR(o[0], 0.8f) && NEAR(o[1], 0) && NEAR(o[2], 0) && o[3] == 0);
        kirby_surround_place((const float[4]){0, 0.6f, 0.2f, 0.2f}, 1, 1, 0, o);          /* hard right, no LFE */
        CHECK(NEAR(o[0], 0) && NEAR(o[1], 0.6f) && NEAR(o[2], 0) && o[3] == 0);
        const float l = cosf(3.14159265f / 8), r = sinf(3.14159265f / 8);                /* half way to the left */
        kirby_surround_place((const float[4]){l, r, 0, 0}, 1, 1, 0, o);
        CHECK(o[1] == 0 && o[0] > 0.3f && o[2] > 0.3f && NEAR(o[0] * o[0] + o[2] * o[2], 1));
        CHECK(NEAR(o[0], half) && NEAR(o[2], half));
        kirby_surround_place((const float[4]){0.5f, 0.3f, 0, 0}, 1, 0.5f, 0, o);          /* half way: the power kept */
        CHECK(NEAR(o[0] * o[0] + o[1] * o[1] + o[2] * o[2], 0.34f) && o[2] > 0 && o[0] > o[1]);
        kirby_surround_place((const float[4]){0.5f, 0.3f, 0, 0}, 1, 0, 0, o);             /* centre 0: the game's */
        CHECK(o[0] == 0.5f && o[1] == 0.3f && o[2] == 0);
        kirby_surround_place((const float[4]){0, 0, 0, 0}, 1, 1, 1, o);                   /* silence */
        CHECK(o[0] == 0 && o[1] == 0 && o[2] == 0 && o[3] == 0);
        return 0;
    }
    if (!strcmp(c, "env")) {   /* HOS_KIRBY_CENTRE=0 HOS_KIRBY_LFE=100 */
        CHECK(sink(2, 0, 1, 6, in) == 6);
        mix(0.6f, 0.6f, 0, 0, 1, 2, 2, 1);
        CHECK(NEAR(matrix()[0], 0.6f) && NEAR(matrix()[4], 0) && NEAR(matrix()[5], sqrtf(0.72f)));
        return 0;
    }
    CHECK(kirby_surround_on() && kirby_surround_on() && asked == 1);   /* (asked once) */
    CHECK(sine_out(1000) > 0.9f);                                       /* (no six-input sink yet: the LFE untouched) */
    mix(0.6f, 0.6f, 0.2f, 0.2f, 1, 2, 2, 1);                            /* (nor any mix) */
    CHECK(matrix()[4] == 0 && matrix()[0] == 0.6f);
    CHECK(sink(2, 0, 1, 2, in) == 2 && in[2] == 0 && !logs);           /* (a final mix of two buffers: nothing to take) */
    CHECK(sink(2, 1, 0, 6, in) == 2 && in[0] == 1 && !logs);           /* (not the game's {0, 1}) */
    CHECK(sink(6, 0, 1, 6, in) == 6 && in[2] == 0 && !logs);           /* (six inputs already: the game's own) */
    CHECK(sink(2, 0, 1, 6, in) == 6 && !memcmp(in, six, 6) && logs == 1);

    const float a = sqrtf(0.72f);
    mix(0.6f, 0.6f, 0.2f, 0.2f, 1, 2, 2, 1);                            /* a sound effect in the middle */
    float *m = matrix();
    CHECK(NEAR(m[0], 0) && NEAR(m[1], 0) && NEAR(m[4], a) && NEAR(m[5], 0.5f * sqrtf(0.8f)));
    CHECK(m[2] == 0.2f && m[3] == 0.2f);                                /* (the rear pair the game's) */
    for (int k = 6; k < 24; k++) CHECK(m[k] == ((k % 6) < 2 ? 0.6f : (k % 6) < 4 ? 0.2f : 0));   /* (other buses) */
    mix(0.6f, 0.6f, 0, 0, 2, 2, 2, 1);                                  /* two channels: no LFE */
    CHECK(NEAR(m[4], a) && m[5] == 0);
    mix(0.6f, 0.6f, 0, 0, 1, 1, 2, 1);                                  /* another output mode */
    CHECK(m[4] == 0 && m[0] == 0.6f);
    mix(0.6f, 0.6f, 0, 0, 1, 2, 1, 1);                                  /* the engine folding to stereo */
    CHECK(m[4] == 0 && m[0] == 0.6f);
    mix(0.6f, 0.6f, 0, 0, 1, 2, 2, 0);                                  /* B without A (explicit volumes) */
    CHECK(m[4] == 0 && m[0] == 0.6f);
    G32(0x100 + 0x174) = 1, sreg(14, 0.6f), sreg(11, 0.6f), sreg(13, 0), sreg(12, 0);
    kirby_surround_mix_a(0x100, 0x400, 0, 2, 2, regs);                  /* the engine's own entries (an override) */
    m[0] = 0.25f, m[1] = 0.25f, m[4] = 0, m[5] = 0;
    kirby_surround_mix_b(0x800);
    CHECK(m[0] == 0.25f && m[4] == 0);
    mem[0xaaa] = 1;                                                     /* buses of two channels (engine +0x712) */
    mix(0.6f, 0.6f, 0, 0, 1, 2, 2, 1);
    CHECK(m[4] == 0 && m[0] == 0.6f);
    mem[0xaaa] = 0;

    const float pass = sine_out(40), stop = sine_out(1000);
    printf("LFE filter: 40 Hz %.3f, 1 kHz %.6f\n", pass, stop);
    CHECK(pass > 0.85f && pass < 1.05f && stop < 0.001f);
    return 0;
}
'''


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--cc", default="cc")
    args = parser.parse_args()

    host = (ROOT / "host/kirby_surround.c").read_text(encoding="utf-8")
    start = host.index("#define KIRBY_SOUND_ENGINE")
    for name in ("int kirby_surround_on(void) {", "void kirby_surround_sink(int *n, int8_t *in, int buffers) {",
                 "void kirby_surround_place(const float in[4], int mono, float centre, float lfe, float out[4]) {",
                 "void kirby_surround_mix_b(uint64_t matrix) {", "void kirby_surround_lfe(float *s, int n) {"):
        block(host, name)   # (each there once: a rename is one clear failure)
    source = host[start:]

    audio = (ROOT / "host/nn_audio.c").read_text(encoding="utf-8")
    assert "int hos_audio_speakers(void) { return au_speakers(); }" in audio, "nn_audio.c does not expose the speakers"
    sink_hle = block(audio, "HLE(_ZN2nn5audio13AddDeviceSinkEPNS0_19AudioRendererConfigEPNS0_14DeviceSinkTypeEPNS0_12FinalMixTypeEPKaiPKc) {")
    hook, logged = sink_hle.find("kirby_surround_sink(&sink_n, sink_in,"), sink_hle.find('hos_log("audio: device sink')
    assert 0 < hook < logged, "AddDeviceSink does not hand its sink to kirby_surround_sink before it logs it"
    frame = block(audio, "static void render_frame(int16_t *pcm, int channels) {")
    spread, lfe, limiter = (frame.find(s) for s in ("au_spread_centre(out, six, centre_spread);",
                                                    "kirby_surround_lfe(out[3], FRAME);", "if (lim_enabled)"))
    assert 0 < spread < lfe < limiter, "render_frame does not low pass the LFE after the centre spread, before the limiter"
    out_channels = block(audio, "static int au_out_channels(int speakers, int sink_inputs) {")
    assert "sink_inputs < 6 ? 2 : speakers" in out_channels, "au_out_channels no longer opens a six-input sink 5.1"

    import kirby_surround
    sites = kirby_surround.sites()
    hooked = sorted((off, text) for off, _, text in sites if text)
    assert hooked == [(0x58400c, kirby_surround.MIX_A_TEXT), (0x5841d8, kirby_surround.MIX_B_TEXT),
                      (0x58ab9c, kirby_surround.ROUTE_TEXT)], "the hooks are not the route, A and B"
    assert "kirby_surround_on()" in kirby_surround.ROUTE_TEXT and "c->vreg[0][0] = (uint32_t)c->vreg[8][0]" in \
        kirby_surround.ROUTE_TEXT, "the route hook does not set s0 from s8 under kirby_surround_on"
    assert "kirby_surround_mix_a(c->x[20], c->x[24], (uint32_t)c->x[21], (uint32_t)c->x[23], (uint32_t)c->x[8], " \
        "c->vreg)" in kirby_surround.MIX_A_TEXT.replace('"', "").replace("  ", " "), "hook A's registers"
    assert "kirby_surround_mix_b(c->x[19])" in kirby_surround.MIX_B_TEXT, "hook B's matrix is not x19"
    assert {off for off, _, _ in sites} >= {0x58ab50, 0x58ab6c, 0x58ab80, 0x58aba0, 0x583ffc, 0x584000}, \
        "the fold's and the centre's words are not checked"
    lift = (ROOT / "nx2/lift.py").read_text(encoding="utf-8")
    assert "kirby_surround.install(L, img, mod[\"base\"]" in lift, "nx2/lift.py does not install nx2/kirby_surround.py"

    with tempfile.TemporaryDirectory(prefix="kirby-surround-") as tmp:
        work = Path(tmp)
        src, exe = work / "fixture.c", work / ("fixture.exe" if os.name == "nt" else "fixture")
        src.write_text(FIXTURE.replace("@SOURCE@", source), encoding="utf-8")
        subprocess.run([args.cc, "-std=gnu11", "-Wall", "-Wextra", "-Werror", str(src), "-o", str(exe), "-lm"],
                       check=True)
        env = {k: v for k, v in os.environ.items() if not k.startswith("HOS_KIRBY_")}
        for case in ("surround", "stereo", "other-build", "place"):
            subprocess.run([str(exe), case], check=True, env=env)
        subprocess.run([str(exe), "env"], check=True, env=dict(env, HOS_KIRBY_CENTRE="0", HOS_KIRBY_LFE="100"))
    print("PASS: with 5.1 speakers the game's sink takes its final mix's six buffers (0 1 4 5 2 3), the route hook "
          "drops the fold, a voice's front is panned over three speakers with its power kept and a sound effect sends "
          "its volume to the low passed LFE; stereo, another build or another sink: the game's")


if __name__ == "__main__":
    main()
