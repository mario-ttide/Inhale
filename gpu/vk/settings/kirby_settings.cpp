// (inhale) This game's settings the renderer reads (game/mods/kirby/mod.toml, abi "renderer"), and which game runs. Depth of
// field from the game's snapshot into the options (gpu/vk/kirby_post.h, which leaves the game's DoF programs out); the Frame
// rate read from the snapshot where it is used (kirby_fps_cap, on any thread; host/kirby_fps.c reads the same row). The rows
// are the mod's; the game's menu draws them as any setting's.
#include "settings/kirby_settings.h"
#include "kirby_stereo.h"
#include "settings/module.h"
#include "settings/settings_apply.h"
#include "inhale_env.h"   // (env_int)

namespace mkwvk {

namespace {
/// Which game runs, as the host says once before the first frame (HOS_OPT_OOT_GAME, renderer_option_set): -1 until it
/// says (a renderer built alone), 1 the other game, 0 this fork's
std::atomic<int> other_game{-1};
}  // namespace

bool menu_oot_rows() { return other_game.load(std::memory_order_relaxed) != 0; }
bool menu_hold_oot_rows() { return !menu_oot_rows(); }

bool kirby_option_set(int id, int value) {
    if (id != HOS_OPT_OOT_GAME) return false;
    other_game.store(value != 0, std::memory_order_relaxed);
    return true;
}

// (inhale) Native HDR is drawn directly in this game (gpu/vk/kirby_native.cpp, docs/design.md#2026-11-26-hdr-in-this-game),
// so Native is no longer held at Expanded.
int kirby_hdr(int hdr) { return hdr; }

// The Frame rate's 30, HOS_KIRBY_FPS over it: the game draws 30 (host/kirby_fps.c)
int kirby_fps_cap() {
    static const int kirby_env = env_int("HOS_KIRBY_FPS", 0);
    static const int caps[] = {144, 160, 165, 180, 240, 1000};
    if (kirby_env == 30 || kirby_env == 60 || kirby_env == 120) return kirby_env == 60 ? 0 : kirby_env;
    for (int c : caps) if (kirby_env == c) return c;
    const auto& s = settings_now();
    if (s.kirby_frame_rate == 1) return 30;
    if (s.kirby_frame_rate == 2) return 120;
    if (s.kirby_frame_rate == 3) {
        const int idx = s.kirby_fps_cap;
        return caps[idx >= 0 && idx < 6 ? idx : 0];
    }
    return 0;
}

ON_SETTINGS(kirby, "depth_of_field", "kirby_stereo", "kirby_stereo_depth", "kirby_stereo_convergence", "kirby_stereo_swap") {
    opts.dof = now.depth_of_field;
    kirby_stereo::opt_mode = now.kirby_stereo;
    kirby_stereo::opt_depth = now.kirby_stereo_depth;
    kirby_stereo::opt_convergence = now.kirby_stereo_convergence;
    kirby_stereo::opt_swap = now.kirby_stereo_swap ? 1 : 0;
}
} // namespace mkwvk
