// (inhale) Stereoscopic 3D for Kirby and the Forgotten Land, Switch 2 Edition: two camera views of every frame, shown side by
// side, over-under, or woven for a LeiaSR light-field display (Acer SpatialLabs, Samsung Odyssey 3D). docs/design.md,
// "stereoscopic 3D".
//
// How: the frame is replayed as the game submitted it (the left eye), then once more at its present (the right eye), as the
// bench replay (vk_replay.cpp bench_frame) replays a frame. In the second replay every uniform buffer that holds the
// scene camera is copied into the stream with that camera moved sideways by the eye separation and its frustum shifted so
// that the convergence distance has no parallax (patch_ubo). The game keeps its camera in several blocks (the view block of
// 0x250 bytes: view, projection, their product and the inverses; the passes' 0x70, 0x90, 0x120 and 0x150 blocks; the
// compute passes' large ones): every matrix of the scene camera found in them is made again from the moved view, so the
// passes that rebuild a position from depth (the deferred lights, the shadow lookups, the fog, the light culling) see the
// same second camera as the geometry. The shadow maps' cameras are other matrices and are left: both eyes take the one
// sun shadow, which is what the scene has. The second replay writes no event, counter or report the game reads.
#pragma once

#include <cstdint>
#include "vk_loader.h"   // (the loader's Vulkan headers, with the Win32 surface; never <vulkan/vulkan.h> first)
#include "kirby_stereo_opts.h"   // (the settings, Mode)

namespace mkwvk {
struct NvnState;
namespace kirby_stereo {

int mode();                // the mode that runs now (the row, or INHALE_STEREO over it); Off while the other game runs
bool second_eye();         // the second eye's replay is being recorded now
void set_second_eye(bool on);

/// (vk_draw.cpp draw, a scene draw) the frame's scene camera taken from the draw's view block
void note_scene_draw(const NvnState& s, uint32_t width, uint32_t height);
/// (vk_draw.cpp, a uniform buffer bound in the second eye) whether it holds the scene camera: a copy of its own then
bool wants_patch(uint64_t addr, uint64_t n);
/// the copy's bytes with the second eye's camera in place of the scene camera's; true: changed
bool patch_ubo(uint8_t* data, uint64_t n);

/// (vk_replay.cpp) a present begins: the pairs' clock
void present_begins();
/// (vk_replay.cpp) a window texture the frame drew holds one eye now: kept in that texture's pair (eye 0 before the second
/// eye's replay, 1 after it)
bool capture_eye(VkCommandBuffer cmd, int eye, VkImage image, VkFormat format, uint32_t w, uint32_t h);
/// the presented window texture's pair (kept at this present or the one before) into it as the mode shows them (side by
/// side, over-under; LeiaSR: left to the weave, or side by side while its weaver does not run). false: no pair for it
bool compose(VkCommandBuffer cmd, VkImage image, VkFormat format, uint32_t w, uint32_t h, const int crop[4]);
void frame_done(bool both);
/// (after the present) the presented window texture's own picture (the first eye's) back in it: the game reads its last
/// window texture as the next frame's history, and the composition is not its picture
bool restore(VkCommandBuffer cmd);
/// a window texture not drawn this frame (the history the frame reads) given the eye's picture of its frame: the second
/// eye's history before its replay (eye 1), the first eye's back after it (eye 0). false: no pair kept for it
bool history_eye(VkCommandBuffer cmd, VkImage image, int eye);

/// (LeiaSR) the shown pair's eyes and the rectangle of them the present shows (x y w h); false: none this present
bool shown_eyes(VkImage eyes[2], int rect[4]);

// ---- LeiaSR (kirby_stereo_leia.cpp): the eyes woven for the display's lenses by the SR runtime's DirectX 11 weaver, which
// draws into a texture Vulkan shares. At each present (vk_replay.cpp stereo_frame): leia_prepare; leia_record_input (the eyes
// side by side into the shared input), its recording waited for; leia_weave (the D3D11 weave, waited for); leia_record_output
// (the woven picture into an image of Vulkan's own). do_present shows leia_woven's picture in place of the game's. ----
/// the runtime, the D3D11 device, the weaver and the shared textures ready for these eyes and this window. false: not now
/// (leia_status says why); compose shows the eyes side by side then
bool leia_prepare(uint32_t eye_w, uint32_t eye_h);
bool leia_running();   // (the weaver made and working: compose leaves the window texture to it)
bool leia_record_input(VkCommandBuffer cmd);
bool leia_weave();
bool leia_record_output(VkCommandBuffer cmd);
/// the woven picture of this present (rows in the window texture's order), its size; VK_NULL_HANDLE: none. Taken once
VkImage leia_woven(uint32_t* w, uint32_t* h);
void leia_shutdown();
/// (vk_main.cpp) VK_KHR_external_memory_win32 enabled: the shared textures can be imported
extern bool ext_memory_win32;

}  // namespace kirby_stereo
}  // namespace mkwvk
