// (inhale) The Expanded pipeline guesser row (gpu/vk/menu/kirby_env_rows.cpp, opts.kirby_guess): the player's way to upstream's
// Compile shaders: All for the next start. All has the shader step build the pipelines the guesser picks (kirby_guesser.h,
// called from vk_predict.cpp; vk_draw.cpp predict_run builds them) into the driver's cache: about 90,000 from this game's
// notes, under 3 minutes on an RTX 5090 with 16 threads (docs/design.md, "2026-12-16: the expanded pipeline guesser" and
// "2026-12-16: a guesser that guesses less"). Upstream sets All only at the build (compile_shaders= in the game folder's inhale_options.ini) or by
// RX_VK_COMPILE_SHADERS, and a start ran the prediction only after a preparation of the programs: a folder already prepared
// never ran it. Here the row sets it, and a start that has no finished prediction runs one, as the --prepare-shaders run
// already did (vk_main.cpp)
#pragma once

namespace kirby_guess {

/// Whether the row makes this start's Compile shaders All: RX_VK_COMPILE_SHADERS (env_set) decides alone when it is there,
/// and the build's compile_shaders= at 1 (build_all) is All already
inline bool row_turns_on(bool env_set, bool build_all, int row) { return !env_set && !build_all && row != 0; }

/// Whether a start runs the prediction: Compile shaders on All, not an update's start, and the programs prepared now, or a
/// prediction left unfinished, or none finished yet (the row just turned on)
inline bool predict_at_start(bool all, bool update, bool prepared, bool pending, bool complete) {
    return all && !update && (prepared || pending || !complete);
}

} // namespace kirby_guess
