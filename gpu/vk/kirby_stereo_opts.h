// (inhale) Stereoscopic 3D's settings and the LeiaSR runtime's state, for the Insert menu's rows (gpu/vk/menu/kirby_stereo.cpp):
// no Vulkan here, as the menu's checks compile the modules without it. kirby_stereo.h says how the eyes are made.
#pragma once

namespace mkwvk {
namespace kirby_stereo {

enum Mode : int { Off = 0, SideBySide = 1, OverUnder = 2, LeiaSR = 3 };

extern int opt_mode;          // (the Stereoscopic 3D row) Mode
extern int opt_depth;         // the parallax of what is far, in tenths of a percent of the picture's width (20: 2%)
extern int opt_convergence;   // the distance with no parallax (the screen's plane), in tenths of the game's units
extern int opt_swap;          // 1: the eyes swapped (cross-eyed viewing of side by side)

/// the LeiaSR runtime's state, for the menu's line
const char* leia_status();

}  // namespace kirby_stereo
}  // namespace mkwvk
