// (inhale) The picture drawn at the output's size, and native HDR (Kirby and the Forgotten Land, Switch 2 Edition):
// docs/design.md, "2026-12-15: the window texture at the output's size, and native HDR".
//
// The output's size. Docked, the game draws its picture into the corner of a 3840 x 2160 window texture, 2560 x 1440 of it
// (nvnWindowSetCrop), whatever the output: Copy makes the 3D scene (drawn at the output's size, host/kirby_res.c) that size,
// the HUD and menus are drawn over it at that size, and the present stretched those 2560 x 1440 pixels to the screen. At a
// 7680 x 2160 output that was three of the screen's columns for each of the picture's. Here each window texture the game
// presents gets an image of the output's size (the crop times a scale s, the same along both axes, so that a fragment
// program's gl_FragCoord is the game's pixel again by the rescaling pass's down factor, 1 / s), every pass the game draws into
// the window texture draws into that image instead, its viewport and scissor scaled by s (vk_draw.cpp targets, dynamic_state),
// and the present shows that image. A 32:9 picture (crop 16:9, stretched by the present) gets the scale of its width: 7680 x
// 4320 for 7680 x 2160, which the present then halves in height. The game's own window texture is given the picture back,
// made smaller, at each present and before a draw samples it (the game reads its last window texture as history, and the
// pause menu captures it); what the GPU writes into the game's texture some other way (the handheld network's compute) is
// taken into the image before the next pass draws there.
//
// Native HDR (the HDR row's Native, with an HDR10 swapchain). The game's scene is linear light in a B10G11R11 target until
// ScreenFilter (5be22000a0782116) tone-maps and grades it to 0 to 1 in place; Copy then draws it into the window texture,
// RGBA8 sRGB. The scene before ScreenFilter is copied aside; at Copy the graded scene is given its highlights back from it
// (shaders/kirby_hdr.comp: below its shoulder the game's grade as it is, towards white the light the scene had, rolled off
// onto the display's peak), Copy draws that into the output-sized image, here RGBA16F, the HUD is drawn over it in linear
// light at the paper white, and the present encodes the light to PQ (shaders/hdr_encode.comp mode 2). The graded scene is
// put back after Copy (the next frame's first post pass reads it).
#pragma once

#include <cstdint>

#include "vk_internal.h"

namespace mkwvk {
struct Texture;
namespace kirby_native {

/// Changes whenever an output-sized image is made or let go (targets() resolved before then are stale)
uint64_t generation();

/// (do_present, replay_mu held, in the present's recording, before anything reads the picture) the presented window texture
/// with its crop: its output-sized image made (or made again for a new output, scale or HDR), the pictures made consistent
/// (the image into the game's texture, or the game's texture into the image when it was written some other way)
void note_present(VkCommandBuffer cmd, Texture* tex, const int crop[4]);
/// The picture to show for the presented texture: the output-sized image (its whole), and whether it is linear light
/// (native HDR) rather than sRGB-encoded bytes. False: the game's texture as before
struct Source {
    VkImage image = VK_NULL_HANDLE;
    VkImageView view = VK_NULL_HANDLE;   // (sampled: UNORM bytes, or the linear RGBA16F)
    uint32_t w = 0, h = 0;
    bool linear = false;
};
bool present_source(const Texture* tex, Source* out);
/// Whether presents now show linear light (framegen_hdr's mode 2)
bool present_linear();

/// A pass's colour target 0, the game's window texture: drawn into its output-sized image instead. `format` is the
/// format the draw renders in, changed to the image's (RGBA16F with native HDR). Out: the image's view, size, the scale and
/// the crop's corner (the game's pixel x maps to (x - x0) * scale). False: drawn where the game asked
struct Redirect {
    VkImageView view = VK_NULL_HANDLE;
    VkFormat format = VK_FORMAT_UNDEFINED;
    uint32_t w = 0, h = 0;
    float scale = 0.0f;
    int32_t x0 = 0, y0 = 0;
};
bool redirect(const Texture* tex, uint32_t level, uint32_t layer, VkFormat format, Redirect* out);
/// The same pass's depth target (the HUD's and the menus' passes have the scene's): an image of the colour image's size
/// in its format, that depth's part under the crop scaled into it (before_pass). Out: its view. False: no such image
/// here (the format cannot be blitted, or no memory): the pass is drawn where the game asked
bool redirect_depth(const Texture* color, const Texture* depth, uint32_t level, uint32_t layer, VkFormat format,
                    VkImageView* view);
/// (begin_pass, outside a pass) a pass into tex's image begins: the game's texture taken into it first when the GPU wrote
/// that since, and the depth target's (depth: the pass's, or null) into its image likewise. The pass then holds the newer
/// pictures
void before_pass(VkCommandBuffer cmd, Texture* tex, const Texture* depth);
/// (texture_written) the GPU wrote the game's texture itself (not through the image)
void written(const Texture* tex);
/// around begin_pass's texture_written of a redirected target
void writing_image(bool on);
/// (a draw that samples tex, outside a pass) the image's picture into the game's texture when it is newer
bool before_sample(VkCommandBuffer cmd, const Texture* tex);

/// (a draw into a redirected pass, after color_types_of) A blended draw into the RGBA16F image (native HDR) gets its colour
/// output clamped to 0..1, as the game's RGBA8 window texture stores it: a fixed-point target clamps what a fragment program
/// writes before blending, a float one does not. The world map's stage banner multiplies the picture under it by its colour
/// (blend ZERO, SRC_COLOR) and writes more than 1 there: nothing on the console, the picture under it 2.4 times as bright
/// here (docs/design.md, "The stage banner's box"). Copy, which draws the scene's light above 1, does not blend
void fixed_point_outputs(VkFormat format, uint32_t blend_en, uint8_t types[8]);

/// Native HDR runs now (the HDR row's Native on an HDR10 swapchain, this game)
bool hdr_active();
/// (draw: ScreenFilter's draw, outside a pass) its target, the scene, copied aside as it is before the tone map
bool scene_before_tonemap(VkCommandBuffer cmd, uint64_t program, Texture* target);
/// (draw: Copy of the scene into the window texture, the scene kept aside to be put back) the scene given its highlights.
/// False: left as it is
bool scene_upgrade(VkCommandBuffer cmd, Texture* scene);

}  // namespace kirby_native
}  // namespace mkwvk
