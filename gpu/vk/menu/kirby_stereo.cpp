// (inhale) The Insert menu's Stereoscopic 3D rows (gpu/vk/kirby_stereo.h), in the Graphics tab: the mode, the depth, the
// convergence and the eyes' order. Each applies at once.
#include "menu_module.h"
#include "../kirby_stereo_opts.h"

namespace mkwvk {

namespace kirby_stereo {   // (the rows' values: here, where the layout-only build of the checks has them too)
int opt_mode = 0;
int opt_depth = 20;          // (2% of the width at infinity)
int opt_convergence = 60;    // (6 units: about the gameplay camera's distance to Kirby)
int opt_swap = 0;
}  // namespace kirby_stereo

MENU_MODULE(kirby_stereo) {
    using namespace kirby_stereo;
    menu::tab("graphics")
        .heading("stereo3d", "Stereoscopic 3D", menu::after("detail"))
        .row({.key = "stereo_mode",
              .label = "Stereoscopic 3D",
              .help = "Two camera views of every frame, one for each eye. Side by side and Over-under are for 3D TVs, "
                      "projectors and headsets (each eye at half the width or height). LeiaSR weaves the two views for a "
                      "light-field display such as Acer SpatialLabs or Samsung Odyssey 3D (its runtime must be installed; "
                      "the game in a window or full screen on that display). Each frame is drawn twice: the GPU does about "
                      "twice the work.",
              .kind = menu::Kind::Choice,
              .value = &opt_mode,
              .lo = 0, .hi = 3,
              .choices = {"Off", "Side by side", "Over-under", "LeiaSR"},
              .preset_exempt = true,
              .hint = MENU_HOOK([](int v, int variant) -> const char* {
                  if (variant > 0) return nullptr;
                  return v == LeiaSR ? leia_status() : nullptr;
              })})
        .row({.key = "stereo_depth",
              .label = "3D depth",
              .help = "How far apart the eyes' pictures are for what is far away, in percent of the picture's width.",
              .kind = menu::Kind::Slider,
              .value = &opt_depth,
              .lo = 0, .hi = 60, .step = 2,
              .preset_exempt = true,
              .shown = [] { return opt_mode != Off; },
              .text = [](int v) {
                  char b[16];
                  snprintf(b, sizeof b, "%.1f%%", v / 10.0);
                  return std::string(b);
              }})
        .row({.key = "stereo_convergence",
              .label = "3D convergence",
              .help = "The distance from the camera that is at the screen: nearer comes out of the screen, farther goes "
                      "into it. Smaller brings the world out.",
              .kind = menu::Kind::Slider,
              .value = &opt_convergence,
              .lo = 5, .hi = 400, .step = 5,
              .preset_exempt = true,
              .shown = [] { return opt_mode != Off; },
              .text = [](int v) {
                  char b[16];
                  snprintf(b, sizeof b, "%.1f", v / 10.0);
                  return std::string(b);
              }})
        .row({.key = "stereo_swap",
              .label = "Swap eyes",
              .help = "The left and right pictures swapped (for cross-eyed viewing, or a display that takes them the other "
                      "way round).",
              .kind = menu::Kind::Toggle,
              .value = &opt_swap,
              .lo = 0, .hi = 1,
              .preset_exempt = true,
              .shown = [] { return opt_mode == SideBySide || opt_mode == OverUnder; }});
}

} // namespace mkwvk
