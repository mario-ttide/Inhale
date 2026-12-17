// (inhale) Stereoscopic 3D: the second eye's camera, the eyes' images and their composition. kirby_stereo.h says how the
// two eyes are made; docs/design.md, "stereoscopic 3D", why.
#include "kirby_stereo.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <unordered_map>

#include "vk_internal.h"
#include "vk_state.h"
#include "vk_texture.h"
#include "menu_module.h"   // (menu_oot_rows: the other game runs)
#include "vk_work.h"   // (after the others: its commands go through the recorder, in order with the draws' and its barriers')

namespace mkwvk {
namespace kirby_stereo {

namespace {

std::atomic<bool> eye_b{false};

int env_mode() {
    static const int m = [] {
        const char* e = getenv("INHALE_STEREO");
        if (!e || !*e) return -1;
        if (!strcmp(e, "sbs")) return (int)SideBySide;
        if (!strcmp(e, "ou")) return (int)OverUnder;
        if (!strcmp(e, "leia")) return (int)LeiaSR;
        return atoi(e);
    }();
    return m;
}

// ---- the scene camera of this frame, as the left eye's draws had it ----
struct Camera {
    double V[3][4];    // world to view, rows (the fourth is 0 0 0 1)
    double P[4][4];    // the projection, rows (reversed depth; its w row 0 0 -1 0)
    uint64_t frame = 0;
    uint32_t pixels = 0;
    bool valid = false;
};
std::mutex cam_mu;
Camera cam_now;      // (being taken from this frame's draws)
Camera cam_frame;    // (the one the second eye of this frame uses: taken at the present)

// The matrices the second eye replaces: each kind as the game stores it (rows of 4 floats), the scene camera's and the second
// eye's, made at the start of the second eye's replay
enum Kind { kP, kV, kVP, kIP, kIV, kIVP, kPos, kKinds };
struct Templates {
    float from[kKinds][16], to[kKinds][16];
    float tol[kKinds][4];   // (near_rows' tolerance of each row: made with the templates, not at every word of a search)
    int rows[kKinds];
    bool on = false;
} tm;

void mul4(const double a[4][4], const double b[4][4], double o[4][4]) {
    for (int i = 0; i < 4; i++)
        for (int j = 0; j < 4; j++) {
            double s = 0;
            for (int k = 0; k < 4; k++) s += a[i][k] * b[k][j];
            o[i][j] = s;
        }
}
bool inv4(const double m[4][4], double o[4][4]) {
    double a[4][8];
    for (int i = 0; i < 4; i++)
        for (int j = 0; j < 8; j++) a[i][j] = j < 4 ? m[i][j] : (j - 4 == i ? 1.0 : 0.0);
    for (int c = 0; c < 4; c++) {
        int p = c;
        for (int r = c + 1; r < 4; r++)
            if (std::abs(a[r][c]) > std::abs(a[p][c])) p = r;
        if (std::abs(a[p][c]) < 1e-12) return false;
        if (p != c)
            for (int j = 0; j < 8; j++) std::swap(a[p][j], a[c][j]);
        const double d = a[c][c];
        for (int j = 0; j < 8; j++) a[c][j] /= d;
        for (int r = 0; r < 4; r++)
            if (r != c) {
                const double f = a[r][c];
                for (int j = 0; j < 8; j++) a[r][j] -= f * a[c][j];
            }
    }
    for (int i = 0; i < 4; i++)
        for (int j = 0; j < 4; j++) o[i][j] = a[i][j + 4];
    return true;
}
void put(float* out, const double m[4][4], int rows) {
    for (int i = 0; i < rows; i++)
        for (int j = 0; j < 4; j++) out[i * 4 + j] = (float)m[i][j];
}

/// The second eye's templates from the scene camera: the right eye at e to the camera's right, its frustum shifted by k so that
/// what is at the convergence distance C has no parallax (k = P00 e / C); the parallax at infinity is then k in NDC, opt_depth
/// tenths of a percent of the width: k = 2 * depth / 1000
bool make_templates(const Camera& c) {
    double V4[4][4], P[4][4];
    for (int i = 0; i < 3; i++)
        for (int j = 0; j < 4; j++) V4[i][j] = c.V[i][j];
    V4[3][0] = V4[3][1] = V4[3][2] = 0, V4[3][3] = 1;
    std::memcpy(P, c.P, sizeof P);
    static const int env_depth = getenv("INHALE_STEREO_DEPTH") ? atoi(getenv("INHALE_STEREO_DEPTH")) : -1;   // (tests: over the row)
    static const int env_conv = getenv("INHALE_STEREO_CONVERGENCE") ? atoi(getenv("INHALE_STEREO_CONVERGENCE")) : -1;
    const double C = std::max(0.1, (env_conv >= 0 ? env_conv : opt_convergence) / 10.0);
    const double k = 2.0 * std::clamp(env_depth >= 0 ? env_depth : opt_depth, 0, 200) / 1000.0;
    if (P[0][0] <= 0) return false;
    const double e = k * C / P[0][0];
    double V4b[4][4], Pb[4][4];
    std::memcpy(V4b, V4, sizeof V4b), std::memcpy(Pb, P, sizeof Pb);
    V4b[0][3] -= e;          // (x in view space less e: the camera moved e to its right)
    Pb[0][2] -= k;           // (clip x + k w, w = -z: P row 3 is 0 0 -1 0)
    double VP[4][4], VPb[4][4], IP[4][4], IPb[4][4], IV[4][4], IVb[4][4], IVP[4][4], IVPb[4][4];
    mul4(P, V4, VP), mul4(Pb, V4b, VPb);
    if (!inv4(P, IP) || !inv4(Pb, IPb) || !inv4(V4, IV) || !inv4(V4b, IVb)) return false;
    mul4(IV, IP, IVP), mul4(IVb, IPb, IVPb);
    put(tm.from[kP], P, 4), put(tm.to[kP], Pb, 4), tm.rows[kP] = 4;
    put(tm.from[kV], V4, 3), put(tm.to[kV], V4b, 3), tm.rows[kV] = 3;
    put(tm.from[kVP], VP, 4), put(tm.to[kVP], VPb, 4), tm.rows[kVP] = 4;
    put(tm.from[kIP], IP, 4), put(tm.to[kIP], IPb, 4), tm.rows[kIP] = 4;
    put(tm.from[kIV], IV, 3), put(tm.to[kIV], IVb, 3), tm.rows[kIV] = 3;
    put(tm.from[kIVP], IVP, 4), put(tm.to[kIVP], IVPb, 4), tm.rows[kIVP] = 4;
    // (the camera's position alone, three words: the view block's +0x1d0, the 0x120 block's +0x70)
    for (int i = 0; i < 3; i++) tm.from[kPos][i] = (float)IV[i][3], tm.to[kPos][i] = (float)IVb[i][3];
    tm.rows[kPos] = 0;
    for (int k = 0; k < kPos; k++)
        for (int i = 0; i < tm.rows[k]; i++) {
            float big = 1e-3f;
            for (int j = 0; j < 4; j++) big = std::max(big, std::abs(tm.from[k][i * 4 + j]));
            tm.tol[k][i] = big * 2e-3f;
        }
    return true;
}

/// Whether the 4-word rows at w are the template's within each row's tolerance, tol (the game's float products and inverses
/// against ours: 0.2% of the row's largest word, make_templates)
bool near_rows(const float* w, const float* t, const float* tol, int rows) {
    for (int i = 0; i < rows; i++)
        for (int j = 0; j < 4; j++)
            if (!(std::abs(w[i * 4 + j] - t[i * 4 + j]) <= tol[i])) return false;
    return true;
}

/// The scene camera's matrices in n bytes of a uniform buffer: replaced by the second eye's when `apply`; how many were found
int scan(uint8_t* data, uint64_t n, bool apply) {
    if (!tm.on) return 0;
    int found = 0;
    const uint64_t words = n / 4;
    float* w = reinterpret_cast<float*>(data);
    for (uint64_t at = 0; at + 3 <= words; at += 4) {
        // (the position: three words, only beside another match of the same block: a lone vector is too common)
        bool pos = true;
        for (int i = 0; i < 3 && pos; i++)
            pos = std::abs(w[at + i] - tm.from[kPos][i]) <= 1e-3f * std::max(1.0f, std::abs(tm.from[kPos][i]));
        if (pos) {
            if (apply && found) std::memcpy(w + at, tm.to[kPos], 12);
            if (!apply && found) return found + 1;
            continue;
        }
        for (int k = 0; k < kPos; k++) {
            const int rows = tm.rows[k];
            if (at + rows * 4 > words) continue;
            if (!near_rows(w + at, tm.from[k], tm.tol[k], rows)) continue;
            // (the view's rows and the inverse view's share most of their first column: their fourth, the translation, tells them
            // apart)
            found++;
            if (!apply) return found;
            std::memcpy(w + at, tm.to[k], (size_t)rows * 16);
            at += (uint64_t)rows * 4 - 4;
            break;
        }
    }
    return found;
}

// ---- which bindings hold the camera, once a frame each ----
std::mutex bind_mu;
std::unordered_map<uint64_t, bool> bind_memo;   // (address ^ size << 48: holds the camera)

// ---- the eyes' images ----
struct EyeImage {
    VkImage image = VK_NULL_HANDLE;
    VmaAllocation alloc = nullptr;
    uint32_t w = 0, h = 0;
    VkFormat format = VK_FORMAT_UNDEFINED;
};

void barrier(VkCommandBuffer cmd, VkImage image, VkImageLayout from, VkImageLayout to) {
    VkImageMemoryBarrier2 b{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2};
    b.srcStageMask = b.dstStageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
    b.srcAccessMask = VK_ACCESS_2_MEMORY_WRITE_BIT;
    b.dstAccessMask = VK_ACCESS_2_MEMORY_READ_BIT | VK_ACCESS_2_MEMORY_WRITE_BIT;
    b.oldLayout = from, b.newLayout = to;
    b.srcQueueFamilyIndex = b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    b.image = image;
    b.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    VkDependencyInfo d{VK_STRUCTURE_TYPE_DEPENDENCY_INFO};
    d.imageMemoryBarrierCount = 1, d.pImageMemoryBarriers = &b;
    vkCmdPipelineBarrier2(cmd, &d);
}

bool eye_image(VkCommandBuffer cmd, EyeImage& e, VkFormat format, uint32_t w, uint32_t h) {
    if (e.image && e.w == w && e.h == h && e.format == format) return true;
    if (e.image) destroy_image_later(e.image, e.alloc), e = {};
    VkImageCreateInfo ci{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
    ci.imageType = VK_IMAGE_TYPE_2D, ci.format = format, ci.extent = {w, h, 1}, ci.mipLevels = 1, ci.arrayLayers = 1;
    ci.samples = VK_SAMPLE_COUNT_1_BIT, ci.tiling = VK_IMAGE_TILING_OPTIMAL;
    ci.usage = VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
    ci.flags = VK_IMAGE_CREATE_MUTABLE_FORMAT_BIT;
    ci.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    if (!create_image(ci, e.image, e.alloc)) {
        static int told;
        if (told++ < 3) logf("stereo: an eye's image (%ux%u, format %d) was not made", w, h, (int)format);
        e = {};
        return false;
    }
    e.w = w, e.h = h, e.format = format;
    barrier(cmd, e.image, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_GENERAL);
    return true;
}

/// the shown rectangle of src (x y w h) into dst's rectangle x y w h
void blit(VkCommandBuffer cmd, VkImage src, const int r[4], VkImage dst, int x, int y, int w, int h) {
    VkImageBlit b{};
    b.srcSubresource = b.dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
    b.srcOffsets[0] = {r[0], r[1], 0};
    b.srcOffsets[1] = {r[0] + r[2], r[1] + r[3], 1};
    b.dstOffsets[0] = {x, y, 0};
    b.dstOffsets[1] = {x + w, y + h, 1};
    vkCmdBlitImage(cmd, src, VK_IMAGE_LAYOUT_GENERAL, dst, VK_IMAGE_LAYOUT_GENERAL, 1, &b, VK_FILTER_LINEAR);
}

}  // namespace

int mode() {
    if (menu_oot_rows()) return Off;
    const int e = env_mode();
    return std::clamp(e >= 0 ? e : opt_mode, 0, 3);
}
bool second_eye() { return eye_b.load(std::memory_order_relaxed); }

void set_second_eye(bool on) {
    if (on) {
        {
            std::lock_guard lk(cam_mu);
            cam_frame = cam_now;
            // (a camera of frames before: the scene was not drawn in this one (a menu over a still picture of it): no 3D)
            if (cam_frame.frame + 2 < texture_frame_no()) cam_frame.valid = false;
        }
        tm.on = cam_frame.valid && make_templates(cam_frame);
        std::lock_guard lk(bind_mu);
        bind_memo.clear();
        static int told;
        if (told < 3 && tm.on)
            told++, logf("stereo: the second eye's camera: P00 %.4f, convergence %.2f, parallax at infinity %.1f%% of the width",
                         cam_frame.P[0][0], opt_convergence / 10.0, opt_depth / 10.0);
    }
    eye_b.store(on, std::memory_order_relaxed);
}

void note_scene_draw(const NvnState& s, uint32_t width, uint32_t height) {
    if (second_eye() || width < 640 || height < 360 || mode() == Off) return;
    // (the view block: 0x250 bytes, the view's four rows at +0, the projection's at +0x40. The vertex stage's binding 5 in the
    // scene's passes; any vertex binding of its shape is taken)
    for (int i = 0; i < 16; i++) {
        const nvn_p_bind_buf& u = s.ubo[0][i];
        if (!u.addr || u.size != 0x250) continue;
        float b[32];
        if (!memory_read_as_submitted(u.addr, b, sizeof b)) continue;
        const float* V = b;
        const float* P = b + 16;
        if (V[12] != 0 || V[13] != 0 || V[14] != 0 || V[15] != 1) continue;
        if (P[12] != 0 || P[13] != 0 || P[14] != -1 || P[15] != 0 || !(P[0] > 0) || !(P[5] > 0)) continue;
        // (a layout's camera, not the scene's: unturned and on the axis, the 2D shapes far before it. The pause menu's: V an
        // identity turn and 0 0 -2435, its near plane 1, not the scene's 0.1. Given the scene's parallax, all of the menu was
        // at infinity, behind the screen: it stays at the screen's depth)
        const bool unturned = std::abs(V[0] - 1) < 1e-5f && std::abs(V[5] - 1) < 1e-5f && std::abs(V[10] - 1) < 1e-5f &&
                              std::abs(V[1]) + std::abs(V[2]) + std::abs(V[4]) + std::abs(V[6]) + std::abs(V[8]) + std::abs(V[9]) < 1e-5f;
        if (unturned && std::abs(V[3]) < 1e-3f && std::abs(V[7]) < 1e-3f) continue;
        const uint64_t f = texture_frame_no();
        std::lock_guard lk(cam_mu);
        if (cam_now.valid && cam_now.frame == f && cam_now.pixels > width * height) return;   // (the largest target wins)
        Camera c;
        for (int r = 0; r < 3; r++)
            for (int j = 0; j < 4; j++) c.V[r][j] = V[r * 4 + j];
        for (int r = 0; r < 4; r++)
            for (int j = 0; j < 4; j++) c.P[r][j] = P[r * 4 + j];
        c.frame = f, c.pixels = width * height, c.valid = true;
        cam_now = c;
        return;
    }
}

bool wants_patch(uint64_t addr, uint64_t n) {
    if (!tm.on || !addr || n < 12) return false;
    const uint64_t key = addr ^ (n << 48);
    {
        std::lock_guard lk(bind_mu);
        const auto it = bind_memo.find(key);
        if (it != bind_memo.end()) return it->second;
    }
    static thread_local std::vector<uint8_t> b;
    const uint64_t k = std::min<uint64_t>(n, 0x10000);
    b.resize(k);
    const bool has = memory_read_as_submitted(addr, b.data(), k) && scan(b.data(), k, false) > 0;
    std::lock_guard lk(bind_mu);
    bind_memo[key] = has;
    return has;
}

bool patch_ubo(uint8_t* data, uint64_t n) {
    const int found = scan(data, n, true);
    static std::atomic<int64_t> patched{0};
    patched.fetch_add(found ? 1 : 0, std::memory_order_relaxed);
    return found > 0;
}

namespace {
// (each window texture the game presents has a pair of its own: the game draws one while it shows the other, so the eyes of the
// texture drawn this frame are shown at the next present. pair_at says which present kept them)
struct Pair {
    VkImage key = VK_NULL_HANDLE;
    EyeImage eye[2];
    uint64_t made_at = 0;   // (the stereo present they were both kept at; 0: not)
    uint64_t used_at = 0;
    int rect[4] = {0, 0, 0, 0};   // (the rectangle of its texture the present showed: x y w h)
};
Pair pairs[4];
uint64_t presents_now = 0;
Pair* shown = nullptr;   // (the pair the present shows now: LeiaSR's weave reads it)
Pair* composed = nullptr;   // (the pair whose composition is in its window texture now: restore)

Pair* pair_for(VkImage key, bool make) {
    for (Pair& p : pairs)
        if (p.key == key) return &p;
    if (!make) return nullptr;
    Pair* old = &pairs[0];
    for (Pair& p : pairs) {
        if (!p.key) return p.key = key, p.made_at = 0, &p;
        if (p.used_at < old->used_at) old = &p;
    }
    old->key = key, old->made_at = 0;   // (its images are made again at their first use if the size differs)
    return old;
}
}  // namespace

void present_begins() { presents_now++; }

bool capture_eye(VkCommandBuffer cmd, int eye, VkImage image, VkFormat format, uint32_t w, uint32_t h) {
    if (eye < 0 || eye > 1 || !image || !w || !h) return false;
    Pair* p = pair_for(image, true);
    p->used_at = presents_now;
    EyeImage& e = p->eye[eye];
    if (!eye_image(cmd, e, format, w, h)) return false;
    VkImageCopy c{};
    c.srcSubresource = c.dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
    c.extent = {w, h, 1};
    vkCmdCopyImage(cmd, image, VK_IMAGE_LAYOUT_GENERAL, e.image, VK_IMAGE_LAYOUT_GENERAL, 1, &c);
    if (eye == 1) p->made_at = presents_now;
    else p->made_at = 0;   // (until its second eye is kept)
    return true;
}

bool compose(VkCommandBuffer cmd, VkImage image, VkFormat format, uint32_t w, uint32_t h, const int crop[4]) {
    const int m = mode();
    shown = nullptr;
    Pair* p = pair_for(image, false);
    // (the pair kept at this present (the texture drawn and shown in one frame) or the one before (drawn, then shown next))
    if (!p || !p->made_at || presents_now - p->made_at > 1) return false;
    if (p->eye[0].w != w || p->eye[0].h != h || p->eye[1].w != w || p->eye[1].h != h) return false;
    p->used_at = presents_now;
    shown = p;
    const int l = opt_swap ? 1 : 0, r = 1 - l;
    // (the rectangle the present shows: the game draws a part of its window texture at a lower resolution)
    int c[4] = {0, 0, (int)w, (int)h};
    if (crop && crop[2] > 0 && crop[3] > 0 && crop[0] >= 0 && crop[1] >= 0 && crop[0] + crop[2] <= (int)w &&
        crop[1] + crop[3] <= (int)h)
        std::memcpy(c, crop, sizeof c);
    std::memcpy(p->rect, c, sizeof c);
    const int x = c[0], y = c[1], cw = c[2], ch = c[3];
    // (LeiaSR: the weave is the present's (leia_woven) and the window texture keeps its picture; side by side while the
    // weaver does not run)
    const bool sbs = m == SideBySide || (m == LeiaSR && !leia_running());
    if (sbs) {
        blit(cmd, p->eye[l].image, c, image, x, y, cw / 2, ch);
        blit(cmd, p->eye[r].image, c, image, x + cw / 2, y, cw - cw / 2, ch);
    } else if (m == OverUnder) {
        // (the left eye over: with a lower-left window origin (this game's) the texture's row 0 is the picture's bottom)
        const int first = host && host->origin_lower_left() ? r : l, second = 1 - first;   // (rows from y, rows from y + ch/2)
        blit(cmd, p->eye[first].image, c, image, x, y, cw, ch / 2);
        blit(cmd, p->eye[second].image, c, image, x, y + ch / 2, cw, ch - ch / 2);
    }
    (void)format;
    composed = (sbs || m == OverUnder) ? p : nullptr;
    return true;
}

namespace {
void copy_whole(VkCommandBuffer cmd, const EyeImage& from, VkImage to) {
    VkImageCopy c{};
    c.srcSubresource = c.dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
    c.extent = {from.w, from.h, 1};
    vkCmdCopyImage(cmd, from.image, VK_IMAGE_LAYOUT_GENERAL, to, VK_IMAGE_LAYOUT_GENERAL, 1, &c);
}
}  // namespace

bool restore(VkCommandBuffer cmd) {
    Pair* p = composed;
    composed = nullptr;
    if (!p || !p->key || !p->eye[0].image) return false;
    copy_whole(cmd, p->eye[0], p->key);
    return true;
}

bool history_eye(VkCommandBuffer cmd, VkImage image, int eye) {
    Pair* p = pair_for(image, false);
    if (!p || !p->made_at || eye < 0 || eye > 1 || !p->eye[eye].image) return false;
    copy_whole(cmd, p->eye[eye], image);
    return true;
}

void frame_done(bool both) {
    static int64_t frames = 0, made = 0;
    frames++, made += both ? 1 : 0;
    if (frames % 1800 == 0)
        logf("stereo: %lld of the last 1800 presents had both eyes (mode %d)", (long long)made, mode()), made = 0;
}

bool shown_eyes(VkImage eyes[2], int rect[4]) {
    if (!shown || !shown->eye[0].image || !shown->eye[1].image || shown->rect[2] <= 0 || shown->rect[3] <= 0) return false;
    const int l = opt_swap ? 1 : 0;
    eyes[0] = shown->eye[l].image, eyes[1] = shown->eye[1 - l].image;
    std::memcpy(rect, shown->rect, sizeof shown->rect);
    return true;
}

}  // namespace kirby_stereo
}  // namespace mkwvk
