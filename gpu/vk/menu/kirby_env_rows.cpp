// (inhale) The Insert menu's rows for this game's switches that were environment variables only: Handheld scene size
// (HOS_SCENE_HEIGHT) and Dynamic resolution (HOS_DYNAMIC_RES) after the Profile, Centre in front speakers
// (HOS_AUDIO_CENTRE) after the Speaker layout, Graphics queue order (HOS_KIRBY_QUEUE_ORDER) on the Debug tab. The host
// reads each once, the variable over the row's line (host/kirby_option.h, host/kirby_res.c), so each applies after a
// restart, and a row whose variable is set is locked. vk_menu.cpp's row_shown hides them while the other game runs
// (kirby_row). And Frame rate (HOS_KIRBY_FPS, 30 or 60) after Dynamic resolution: the host asks for it every present
// (HOS_OPT_KIRBY_FPS, host/kirby_fps.c), so that one applies in play. Keep speed under 20 FPS (HOS_KIRBY_KEEP_SPEED,
// 1 or 0) after it, the same way (HOS_OPT_KIRBY_KEEP_SPEED). Distant animation (HOS_KIRBY_FAR, 0 1 or 2) after that, the
// same way (HOS_OPT_KIRBY_FAR, host/kirby_far.c). And Expanded pipeline guesser after that: Compile shaders All at the next
// start (gpu/vk/kirby_guess.h), locked while RX_VK_COMPILE_SHADERS or the build's compile_shaders=1 decides.
#include "menu_module.h"
#include "../compat/inhale_env.h"   // (env_int)

#include <cstdlib>
#include <cstring>
#include <fstream>
#include <string>

#include "vk_paths.h"   // (game_dir_path: the build's compile_shaders=)

namespace mkwvk {

namespace {
const char* locked_by(const char* name) {
    // (as the host reads them: an on/off switch is set when it is there at all, the height when it is a number)
    if (!strcmp(name, "HOS_KIRBY_FPS")) {   // (a choice only at 30 or 60, as host/kirby_fps.c reads it)
        const int fps = env_int(name, 0);
        return fps == 30 || fps == 60
                   ? "Set by HOS_KIRBY_FPS (inhale_env.txt or the environment): remove that line to choose here."
                   : nullptr;
    }
    if (!strcmp(name, "HOS_KIRBY_KEEP_SPEED")) {   // (a choice only at 0 or 1, as host/kirby_fps.c reads it)
        const int on = env_int(name, -1);
        return on == 0 || on == 1
                   ? "Set by HOS_KIRBY_KEEP_SPEED (inhale_env.txt or the environment): remove that line to choose here."
                   : nullptr;
    }
    if (!strcmp(name, "HOS_KIRBY_FAR")) {   // (a choice only at 0, 1 or 2, as host/kirby_far.c reads it)
        const int reach = env_int(name, -1);   // (not "far": a Windows header macro)
        return reach >= 0 && reach <= 2
                   ? "Set by HOS_KIRBY_FAR (inhale_env.txt or the environment): remove that line to choose here."
                   : nullptr;
    }
    if (!strcmp(name, "HOS_SCENE_HEIGHT") ? env_int(name, -1) < 0 : !getenv(name)) return nullptr;
    if (!strcmp(name, "HOS_SCENE_HEIGHT"))
        return "Set by HOS_SCENE_HEIGHT (inhale_env.txt or the environment): remove that line to choose here.";
    if (!strcmp(name, "HOS_DYNAMIC_RES"))
        return "Set by HOS_DYNAMIC_RES (inhale_env.txt or the environment): remove that line to choose here.";
    if (!strcmp(name, "HOS_AUDIO_CENTRE"))
        return "Set by HOS_AUDIO_CENTRE (inhale_env.txt or the environment): remove that line to choose here.";
    return "Set by HOS_KIRBY_QUEUE_ORDER (inhale_env.txt or the environment): remove that line to choose here.";
}
/// (the Expanded pipeline guesser: Compile shaders chosen without the row, as vk_draw.cpp compile_level_all reads it)
const char* guess_locked() {
    if (getenv("RX_VK_COMPILE_SHADERS"))
        return "Set by RX_VK_COMPILE_SHADERS (or --compile-shaders): remove it to choose here.";
    std::ifstream f(game_dir_path() / "inhale_options.ini");   // (a path outside the ANSI code page too: vk_paths.h)
    for (std::string line; std::getline(f, line);)
        if (!line.compare(0, 16, "compile_shaders="))
            return std::atoi(line.c_str() + 16) == 1 ? "On already: this build was made with Compile shaders on All." : nullptr;
    return nullptr;
}
} // namespace

MENU_MODULE(kirby_env_rows) {
    menu::tab("graphics")
        .row({.key = "handheld_scene_size",
              .label = "Handheld scene size",
              .help = "The size the handheld profile draws the scene at, stretched to the screen. Smaller is faster on a slow "
                      "graphics card, such as a laptop's integrated one. Applies after a restart.",
              .value = &opts.scene_size,
              .lo = 0, .hi = 4,
              .choices = {"1920 x 1080", "1600 x 900", "1280 x 720", "960 x 540", "640 x 360"},
              .restart = true,
              .preset_exempt = true,
              .shown = [] { return opts.handheld != 0; },
              .locked = [] { return locked_by("HOS_SCENE_HEIGHT"); }}, menu::after("handheld_profile"))
        .row({.key = "kirby_dynamic_res",
              .label = "Dynamic resolution",
              .help = "On: the game lowers the scene's size under load, as on the console. Off keeps it at the Output "
                      "resolution's. Applies after a restart.",
              .kind = menu::Kind::Toggle,
              .value = &opts.kirby_dynres,
              .lo = 0, .hi = 1,
              .restart = true,
              .preset_exempt = true,
              .shown = [] { return opts.handheld == 0; },
              .locked = [] { return locked_by("HOS_DYNAMIC_RES"); }}, menu::after("handheld_scene_size"))
        .row({.key = "kirby_frame_rate",
              .label = "Frame rate",
              .help = "60 is the game's. 30 draws half the frames at the same game speed, for a graphics card that holds "
                      "30 but swings under 60. On a card that stays under 30 it is slower than 60: leave it at 60 there. "
                      "Applies at once.",
              .value = &opts.kirby_fps,
              .lo = 0, .hi = 1,
              .choices = {"60", "30"},
              .preset_exempt = true,
              .locked = [] { return locked_by("HOS_KIRBY_FPS"); }}, menu::after("kirby_dynamic_res"))
        .row({.key = "kirby_keep_speed",
              .label = "Keep speed under 20 FPS",
              .help = "Off is the game's: under 20 frames a second it goes into slow motion. On keeps the game's speed "
                      "down to 10 frames a second, with larger steps than the game's makers allowed: turn it off if "
                      "something passes through a wall or a floor. Applies at once.",
              .kind = menu::Kind::Toggle,
              .value = &opts.kirby_keep_speed,
              .lo = 0, .hi = 1,
              .preset_exempt = true,
              .locked = [] { return locked_by("HOS_KIRBY_KEEP_SPEED"); }}, menu::after("kirby_frame_rate"))
        .row({.key = "kirby_distant_animation",
              .label = "Distant animation",
              .help = "How far away objects and enemies animate at the full frame rate. The game's: past a middle "
                      "distance at half of it, further at a quarter, and the farthest stand still. Middle distance: "
                      "only the farthest stand still. All distances: every object in view. Applies at once.",
              .value = &opts.kirby_far,
              .lo = 0, .hi = 2,
              .choices = {"The game's", "Middle distance", "All distances"},
              .preset_exempt = true,
              .locked = [] { return locked_by("HOS_KIRBY_FAR"); }}, menu::after("kirby_keep_speed"))
        .row({.key = "kirby_pipeline_guesser",
              .label = "Expanded pipeline guesser",
              .help = "Off: the shader step at the start builds the pipelines your play has needed before. On: the next "
                      "start's shader step also builds the many more the expanded pipeline guesser predicts, once. Using it "
                      "substantially increases how long the shader precompilation step takes (about 3 minutes on a fast "
                      "PC, much longer on a slower one). It should reduce the stutters the standard step leaves, but it "
                      "will not eliminate all of them. Applies at the next start.",
              .kind = menu::Kind::Toggle,
              .value = &opts.kirby_guess,
              .lo = 0, .hi = 1,
              .restart = true,
              .preset_exempt = true,
              .locked = guess_locked}, menu::after("kirby_distant_animation"));
    menu::tab("audio")
        .row({.key = "centre_to_front",
              .label = "Centre in front speakers",
              .help = "In a 5.1 mix, the centre channel also goes to the front pair, so a headset's virtual surround or a "
                      "driver that drops the centre still plays it. Applies after a restart.",
              .kind = menu::Kind::Toggle,
              .value = &opts.centre_front,
              .lo = 0, .hi = 1,
              .restart = true,
              .preset_exempt = true,
              .locked = [] { return locked_by("HOS_AUDIO_CENTRE"); }}, menu::after("audio_output"));
    menu::tab("debug")
        .row({.key = "kirby_queue_order",
              .label = "Graphics queue order",
              .help = "The order the game's graphics work reaches your PC in. Arrival is v0.2.0's, in which the crystal "
                      "covering of the Star-Crossed World stages vanishes for single frames: try it only if the picture "
                      "goes wrong where an older version drew it right. Applies after a restart.",
              .kind = menu::Kind::Toggle,
              .value = &opts.queue_order,
              .lo = 0, .hi = 1,
              .choices = {"Arrival", "The game's"},
              .restart = true,
              .preset_exempt = true,
              .locked = [] { return locked_by("HOS_KIRBY_QUEUE_ORDER"); }});
}

} // namespace mkwvk
