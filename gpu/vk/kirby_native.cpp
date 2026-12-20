// (inhale) The picture drawn at the output's size, and native HDR: kirby_native.h, docs/design.md "2026-12-15: the window
// texture at the output's size, and native HDR".
#include "kirby_native.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <mutex>
#include <vector>

#include "kirby_stereo.h"
#include "shader_recompiler/runtime_info.h"   // (Shader::AttributeType: fixed_point_outputs)
#include "settings/options.h"
#include "settings/settings.h"
#include "vk_builtin_spv.h"
#include "vk_texture.h"
#include "shaders/kirby_hdr_comp_spv.h"
#include "shaders/kirby_window_f16_comp_spv.h"
#include "shaders/kirby_window_rgba8_comp_spv.h"
#include "vk_work.h"   // (after the others: its commands go through the recorder, in order with the draws')

namespace mkwvk {
bool menu_oot_rows();          // (vk_menu.cpp: false only once the host said this game runs)
void descriptors_disturbed();  // (vk_draw.cpp: the draws push all their descriptors again)
void end_pass(VkCommandBuffer cmd);
namespace kirby_native {
namespace {

constexpr VkFormat kLinear = VK_FORMAT_R16G16B16A16_SFLOAT;

struct Pipe {
    VkDescriptorSetLayout set = VK_NULL_HANDLE;
    VkPipelineLayout layout = VK_NULL_HANDLE;
    VkPipeline pipe = VK_NULL_HANDLE;
};

struct Entry {
    Texture* tex = nullptr;   // (compared only: texture_alive says whether it is still there)
    uint64_t gpu = 0;
    VkImage orig = VK_NULL_HANDLE;
    VkFormat orig_format = VK_FORMAT_UNDEFINED;
    int32_t cx = 0, cy = 0;
    uint32_t cw = 0, ch = 0;          // (the crop the image is made for)
    float scale = 1.0f;
    uint32_t w = 0, h = 0;
    bool linear = false;
    VkImage image = VK_NULL_HANDLE;
    VmaAllocation alloc = nullptr;
    VkImageView view_unorm = VK_NULL_HANDLE, view_srgb = VK_NULL_HANDLE, view_linear = VK_NULL_HANDLE;
    VkImageView orig_srgb = VK_NULL_HANDLE, orig_storage = VK_NULL_HANDLE;
    bool hires_newer = false, orig_newer = true;   // (made: the game's picture taken in first)
};

/// A depth target drawn with a window texture (the HUD's passes): its image at the window image's size
struct Depth {
    const Texture* tex = nullptr;
    uint64_t gpu = 0;
    VkImage orig = VK_NULL_HANDLE;
    VkFormat format = VK_FORMAT_UNDEFINED;
    uint32_t w = 0, h = 0;
    VkImage image = VK_NULL_HANDLE;
    VmaAllocation alloc = nullptr;
    VkImageView view = VK_NULL_HANDLE;
    bool fresh = true, orig_newer = true;   // (fresh: its layout not set yet)
};

std::mutex mu;
std::vector<Entry> entries;
std::vector<Depth> depths;
std::atomic<uint64_t> gen{1};
std::atomic<bool> linear_now{false};
thread_local bool writing = false;

// (images and views let go: destroy_image_later destroys at once, on the reaper's thread, and work in flight still used
// them: the frame's draws into the old image, the present that showed it. A remade image (another output size, HDR on or
// off) lost the device at the next draw. So they wait, as vk_fsr3_inputs.cpp's: freed once the GPU's timeline is past
// vk_retirement_value at their letting go and 4 replay frames have gone by; never at 0 (no safe value: kept))
struct Dead { uint64_t frame; uint64_t value; std::function<void()> free; };
std::vector<Dead> dead;
std::mutex dead_mu;   // (the HDR scene's draws let go of theirs outside mu)
void later(std::function<void()> f) {
    std::lock_guard lk(dead_mu);
    dead.push_back({texture_frame_no(), vk_retirement_value(), std::move(f)});
}
void free_dead() {
    std::lock_guard lk(dead_mu);
    const uint64_t now = texture_frame_no(), done = vk_timeline_completed();
    for (size_t i = 0; i < dead.size();) {
        if (now - dead[i].frame > 4 && dead[i].value && done >= dead[i].value) {
            dead[i].free();
            dead[i] = std::move(dead.back());
            dead.pop_back();
        } else {
            i++;
        }
    }
}
void retire(VkImage image, VmaAllocation alloc, std::vector<VkImageView> views) {
    later([image, alloc, views = std::move(views)] { destroy_image_later(image, alloc, views); });
}

Pipe win_rgba8, win_f16, hdr_pipe;
bool pipes_tried = false, pipes_ok = false;
VkSampler linear_sampler = VK_NULL_HANDLE, nearest_sampler = VK_NULL_HANDLE;

void barrier(VkCommandBuffer cmd) {
    VkMemoryBarrier2 b{VK_STRUCTURE_TYPE_MEMORY_BARRIER_2};
    b.srcStageMask = b.dstStageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
    b.srcAccessMask = VK_ACCESS_2_MEMORY_WRITE_BIT;
    b.dstAccessMask = VK_ACCESS_2_MEMORY_READ_BIT | VK_ACCESS_2_MEMORY_WRITE_BIT;
    VkDependencyInfo d{VK_STRUCTURE_TYPE_DEPENDENCY_INFO};
    d.memoryBarrierCount = 1;
    d.pMemoryBarriers = &b;
    vkCmdPipelineBarrier2(cmd, &d);
}
void to_general(VkCommandBuffer cmd, VkImage image) {
    VkImageMemoryBarrier2 b{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2};
    b.srcStageMask = b.dstStageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
    b.dstAccessMask = VK_ACCESS_2_MEMORY_READ_BIT | VK_ACCESS_2_MEMORY_WRITE_BIT;
    b.oldLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    b.newLayout = VK_IMAGE_LAYOUT_GENERAL;
    b.srcQueueFamilyIndex = b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    b.image = image;
    b.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    VkDependencyInfo d{VK_STRUCTURE_TYPE_DEPENDENCY_INFO};
    d.imageMemoryBarrierCount = 1;
    d.pImageMemoryBarriers = &b;
    vkCmdPipelineBarrier2(cmd, &d);
}

bool make_pipe(Pipe& p, const uint32_t* code, size_t bytes, std::initializer_list<VkDescriptorType> types, uint32_t push) {
    std::vector<VkDescriptorSetLayoutBinding> b;
    for (VkDescriptorType t : types) b.push_back({(uint32_t)b.size(), t, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr});
    VkDescriptorSetLayoutCreateInfo li{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
    li.flags = VK_DESCRIPTOR_SET_LAYOUT_CREATE_PUSH_DESCRIPTOR_BIT_KHR;
    li.bindingCount = (uint32_t)b.size();
    li.pBindings = b.data();
    if (vkCreateDescriptorSetLayout(dev.device, &li, nullptr, &p.set) != VK_SUCCESS) return false;
    const VkPushConstantRange pr{VK_SHADER_STAGE_COMPUTE_BIT, 0, push};
    VkPipelineLayoutCreateInfo pi{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
    pi.setLayoutCount = 1;
    pi.pSetLayouts = &p.set;
    pi.pushConstantRangeCount = 1;
    pi.pPushConstantRanges = &pr;
    if (vkCreatePipelineLayout(dev.device, &pi, nullptr, &p.layout) != VK_SUCCESS) return false;
    VkShaderModuleCreateInfo mi{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
    mi.codeSize = bytes;
    mi.pCode = code;
    VkShaderModule m = VK_NULL_HANDLE;
    if (vkCreateShaderModule(dev.device, &mi, nullptr, &m) != VK_SUCCESS) return false;
    VkComputePipelineCreateInfo ci{VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO};
    ci.stage.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    ci.stage.stage = VK_SHADER_STAGE_COMPUTE_BIT;
    ci.stage.module = m;
    ci.stage.pName = "main";
    ci.layout = p.layout;
    const VkResult r = vkCreateComputePipelines(dev.device, VK_NULL_HANDLE, 1, &ci, nullptr, &p.pipe);
    vkDestroyShaderModule(dev.device, m, nullptr);
    return r == VK_SUCCESS;
}
bool pipes() {
    if (pipes_tried) return pipes_ok;
    pipes_tried = true;
    if (!dev.push_descriptor || !vkCmdPushDescriptorSetKHR) {
        logf("vk: native size: no push descriptors on this device: the picture as the game draws it");
        return false;
    }
    const VkDescriptorType S = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, I = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE;
    pipes_ok = make_pipe(win_rgba8, BUILTIN_SPV_ARGS(KIRBY_WINDOW_RGBA8_COMP_SPV), {S, I}, 32) &&
               make_pipe(win_f16, BUILTIN_SPV_ARGS(KIRBY_WINDOW_F16_COMP_SPV), {S, I}, 32);
    if (pipes_ok && !make_pipe(hdr_pipe, BUILTIN_SPV_ARGS(KIRBY_HDR_COMP_SPV), {S, I, I}, 32)) {
        hdr_pipe = {};
        logf("vk: native HDR: its pass was not made: HDR shows the game's graded picture");
    }
    VkSamplerCreateInfo si{VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
    si.addressModeU = si.addressModeV = si.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    si.maxLod = 0.25f;
    pipes_ok = pipes_ok && vkCreateSampler(dev.device, &si, nullptr, &nearest_sampler) == VK_SUCCESS;
    si.magFilter = si.minFilter = VK_FILTER_LINEAR;
    pipes_ok = pipes_ok && vkCreateSampler(dev.device, &si, nullptr, &linear_sampler) == VK_SUCCESS;
    if (!pipes_ok) logf("vk: native size: its passes were not made: the picture as the game draws it");
    return pipes_ok;
}
void run(VkCommandBuffer cmd, const Pipe& p, std::initializer_list<std::pair<VkImageView, VkSampler>> bindings,
         uint32_t gx, uint32_t gy, const void* push, uint32_t push_bytes) {
    VkDescriptorImageInfo ii[4];
    VkWriteDescriptorSet ws[4];
    uint32_t n = 0;
    for (const auto& [view, sampler] : bindings) {
        ii[n] = {sampler, view, VK_IMAGE_LAYOUT_GENERAL};
        ws[n] = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
        ws[n].dstBinding = n;
        ws[n].descriptorCount = 1;
        ws[n].descriptorType = sampler ? VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER : VK_DESCRIPTOR_TYPE_STORAGE_IMAGE;
        ws[n].pImageInfo = &ii[n];
        n++;
    }
    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, p.pipe);
    vkCmdPushDescriptorSetKHR(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, p.layout, 0, n, ws);
    vkCmdPushConstants(cmd, p.layout, VK_SHADER_STAGE_COMPUTE_BIT, 0, push_bytes, push);
    vkCmdDispatch(cmd, gx, gy, 1);
    descriptors_disturbed();   // (the replay's own compute pushes everything again)
}

VkImageView make_view(VkImage image, VkFormat f, VkImageUsageFlags usage) {
    VkImageViewUsageCreateInfo u{VK_STRUCTURE_TYPE_IMAGE_VIEW_USAGE_CREATE_INFO};
    u.usage = usage;
    VkImageViewCreateInfo vi{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
    vi.pNext = &u;
    vi.image = image;
    vi.viewType = VK_IMAGE_VIEW_TYPE_2D;
    vi.format = f;
    vi.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    VkImageView v = VK_NULL_HANDLE;
    return vkCreateImageView(dev.device, &vi, nullptr, &v) == VK_SUCCESS ? v : VK_NULL_HANDLE;
}

void drop(Entry& e) {
    std::vector<VkImageView> views;
    for (VkImageView v : {e.view_unorm, e.view_srgb, e.view_linear, e.orig_srgb, e.orig_storage})
        if (v) views.push_back(v);
    if (e.image) retire(e.image, e.alloc, std::move(views));
    else if (!views.empty()) retire(VK_NULL_HANDLE, nullptr, std::move(views));
    e = Entry{};
    gen.fetch_add(1, std::memory_order_relaxed);
}

void drop(Depth& d) {
    if (d.image) retire(d.image, d.alloc, {d.view});
    d = Depth{};
    gen.fetch_add(1, std::memory_order_relaxed);
}
VkImageAspectFlags depth_aspects(VkFormat f) {
    VkImageAspectFlags a = 0;
    if (f != VK_FORMAT_S8_UINT) a |= VK_IMAGE_ASPECT_DEPTH_BIT;
    if (has_stencil(f)) a |= VK_IMAGE_ASPECT_STENCIL_BIT;
    return a;
}

bool rgba8(VkFormat f) { return f == VK_FORMAT_R8G8B8A8_UNORM || f == VK_FORMAT_R8G8B8A8_SRGB; }

/// The picture's size the run started with (the Output resolution's, the shape the host gave it): what the image is made at
void picture(uint32_t* w, uint32_t* h) {
    static uint32_t pw = 0, ph = 0;
    static uint64_t asked = 0;
    if (!pw || ++asked % 600 == 0) {
        if (const char* e = getenv("HOS_KIRBY_NATIVE_SIZE"); e && sscanf(e, "%ux%u", &pw, &ph) == 2) {
        } else {
            if (settings_start().handheld_profile) pw = 1536, ph = 864;
            else if (host && host->output_picture) host->output_picture(&pw, &ph);
        }
    }
    *w = pw, *h = ph;
}

bool wanted() {
    static const bool off = [] { const char* e = getenv("HOS_KIRBY_NATIVE"); return e && *e && atoi(e) == 0; }();
    return !off && !menu_oot_rows() && kirby_stereo::mode() == 0;
}

/// The game's texture's part [cx, cx + cw) x [cy, cy + ch) into the image (in), or the image into it (out)
void transfer(VkCommandBuffer cmd, Entry& e, bool into_image) {
    if (!pipes()) return;
    barrier(cmd);
    struct { float uv[4]; int32_t rect[4]; } pc{};
    if (into_image) {
        const float tw = (float)e.tex->width, th = (float)e.tex->height;
        pc = {{e.cx / tw, e.cy / th, (e.cx + e.cw) / tw, (e.cy + e.ch) / th}, {0, 0, (int32_t)e.w, (int32_t)e.h}};
        run(cmd, e.linear ? win_f16 : win_rgba8, {{e.orig_srgb, linear_sampler}, {e.linear ? e.view_linear : e.view_unorm, VK_NULL_HANDLE}},
            (e.w + 7) / 8, (e.h + 7) / 8, &pc, sizeof pc);
    } else {
        pc = {{0, 0, 1, 1}, {e.cx, e.cy, (int32_t)e.cw, (int32_t)e.ch}};
        run(cmd, win_rgba8, {{e.linear ? e.view_linear : e.view_srgb, linear_sampler}, {e.orig_storage, VK_NULL_HANDLE}},
            (e.cw + 7) / 8, (e.ch + 7) / 8, &pc, sizeof pc);
    }
    barrier(cmd);
}

Entry* find(const Texture* tex) {
    for (Entry& e : entries)
        if (e.tex == tex && e.image && tex && tex->image == e.orig) return &e;
    return nullptr;
}

// ---- native HDR's scene ----
struct HdrScene {
    VkImage before = VK_NULL_HANDLE;
    VmaAllocation alloc = nullptr;
    VkImageView before_view = VK_NULL_HANDLE;
    uint32_t w = 0, h = 0;
    VkFormat format = VK_FORMAT_UNDEFINED;
    uint64_t frame = ~0ull;   // (the frame it was taken in)
    VkImage stats = VK_NULL_HANDLE;
    VmaAllocation stats_alloc = nullptr;
    VkImageView stats_view = VK_NULL_HANDLE;
    bool stats_cleared = false;
    VkImage scene = VK_NULL_HANDLE;   // (the scene target its storage view is of)
    VkImageView scene_storage = VK_NULL_HANDLE;
    bool failed = false;
} hs;

}  // namespace

uint64_t generation() { return gen.load(std::memory_order_relaxed); }

bool present_linear() { return linear_now.load(std::memory_order_relaxed); }

bool hdr_active() { return wanted() && dev.hdr && settings_now().hdr == 2; }

void fixed_point_outputs(VkFormat format, uint32_t blend_en, uint8_t types[8]) {
    if (format == kLinear && (blend_en & 1) && types[0] == (uint8_t)Shader::AttributeType::Float)
        types[0] = (uint8_t)Shader::AttributeType::FloatClamped;
}

void note_present(VkCommandBuffer cmd, Texture* tex, const int crop[4]) {
    std::lock_guard lk(mu);
    free_dead();
    // (the textures gone since: their images too)
    for (Entry& e : entries)
        if (e.image && (!texture_alive(e.gpu, e.tex, e.orig))) drop(e);
    entries.erase(std::remove_if(entries.begin(), entries.end(), [](const Entry& e) { return !e.image; }), entries.end());
    for (Depth& d : depths) {   // (gone, or of a size no window image has now)
        const bool sized = std::any_of(entries.begin(), entries.end(), [&](const Entry& e) { return e.w == d.w && e.h == d.h; });
        if (d.image && (!sized || !texture_alive(d.gpu, const_cast<Texture*>(d.tex), d.orig))) drop(d);
    }
    depths.erase(std::remove_if(depths.begin(), depths.end(), [](const Depth& d) { return !d.image; }), depths.end());
    const bool on = wanted() && tex && tex->type == VK_IMAGE_TYPE_2D && tex->samples == VK_SAMPLE_COUNT_1_BIT &&
                    rgba8(tex->format) && (tex->usage & VK_IMAGE_USAGE_STORAGE_BIT) && pipes();
    if (!on) {
        for (Entry& e : entries) drop(e);
        entries.clear();
        for (Depth& d : depths) drop(d);
        depths.clear();
        linear_now.store(false, std::memory_order_relaxed);
        return;
    }
    const bool linear = dev.hdr && settings_now().hdr == 2;
    int32_t cx = 0, cy = 0;
    uint32_t cw = tex->width, ch = tex->height;
    if (crop && crop[2] > 0 && crop[3] > 0 && crop[0] >= 0 && crop[1] >= 0 && (uint32_t)crop[0] < tex->width &&
        (uint32_t)crop[1] < tex->height)
        cx = crop[0], cy = crop[1], cw = std::min<uint32_t>(crop[2], tex->width - cx), ch = std::min<uint32_t>(crop[3], tex->height - cy);
    uint32_t pw = 0, ph = 0;
    picture(&pw, &ph);
    float s = pw && ph ? std::max((float)pw / cw, (float)ph / ch) : 1.0f;
    const float most = (float)dev.props.limits.maxImageDimension2D;
    s = std::min({s, most / cw, most / ch, 4.0f});
    if (s < 1.0f) s = 1.0f;
    if (s < 1.01f && !linear) s = 0.0f;   // (the game's own size: nothing to do)
    Entry* e = find(tex);
    const uint32_t w = s ? (uint32_t)std::lround(cw * s) : 0, h = s ? (uint32_t)std::lround(ch * s) : 0;
    if (e && (e->cx != cx || e->cy != cy || e->cw != cw || e->ch != ch || e->w != w || e->h != h || e->linear != linear)) {
        drop(*e);
        entries.erase(std::remove_if(entries.begin(), entries.end(), [](const Entry& x) { return !x.image; }), entries.end());
        e = nullptr;
    }
    linear_now.store(false, std::memory_order_relaxed);
    if (!s) return;
    if (!e) {
        if (entries.size() >= 4) drop(entries.front()), entries.erase(entries.begin());
        Entry n;
        n.tex = tex, n.gpu = tex->gpu, n.orig = tex->image, n.orig_format = tex->format;
        n.cx = cx, n.cy = cy, n.cw = cw, n.ch = ch, n.scale = s, n.w = w, n.h = h, n.linear = linear;
        VkImageCreateInfo ci{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
        ci.flags = linear ? 0 : VK_IMAGE_CREATE_MUTABLE_FORMAT_BIT | VK_IMAGE_CREATE_EXTENDED_USAGE_BIT;
        ci.imageType = VK_IMAGE_TYPE_2D;
        ci.format = linear ? kLinear : VK_FORMAT_R8G8B8A8_UNORM;
        ci.extent = {w, h, 1};
        ci.mipLevels = ci.arrayLayers = 1;
        ci.samples = VK_SAMPLE_COUNT_1_BIT;
        ci.usage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_STORAGE_BIT |
                   VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
        if (!create_image(ci, n.image, n.alloc)) {
            static int told;
            if (told++ < 3) logf("vk: native size: no %ux%u image (video memory?): the picture as the game draws it", w, h);
            return;
        }
        const VkImageUsageFlags all = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;
        if (linear) {
            n.view_linear = make_view(n.image, kLinear, ci.usage);
        } else {
            n.view_unorm = make_view(n.image, VK_FORMAT_R8G8B8A8_UNORM, all | VK_IMAGE_USAGE_STORAGE_BIT);
            n.view_srgb = make_view(n.image, VK_FORMAT_R8G8B8A8_SRGB, all);
        }
        n.orig_srgb = make_view(tex->image, VK_FORMAT_R8G8B8A8_SRGB, VK_IMAGE_USAGE_SAMPLED_BIT);
        n.orig_storage = make_view(tex->image, VK_FORMAT_R8G8B8A8_UNORM, VK_IMAGE_USAGE_STORAGE_BIT);
        if ((linear ? !n.view_linear : (!n.view_unorm || !n.view_srgb)) || !n.orig_srgb || !n.orig_storage) {
            drop(n);
            logf("vk: native size: the image's views were not made: the picture as the game draws it");
            return;
        }
        to_general(cmd, n.image);
        entries.push_back(n);
        e = &entries.back();
        gen.fetch_add(1, std::memory_order_relaxed);
        static int told;
        if (told++ < 4)
            logf("vk: native size: window texture %ux%u, crop %d,%d %ux%u, drawn at %ux%u (scale %.3f) for a %ux%u picture%s",
                 tex->width, tex->height, cx, cy, cw, ch, w, h, s, pw, ph, linear ? ", RGBA16F linear light (native HDR)" : "");
    }
    if (e->orig_newer) transfer(cmd, *e, true);
    else if (e->hires_newer) transfer(cmd, *e, false);
    e->orig_newer = e->hires_newer = false;
    linear_now.store(e->linear, std::memory_order_relaxed);
}

bool present_source(const Texture* tex, Source* out) {
    std::lock_guard lk(mu);
    const Entry* e = find(tex);
    if (!e) return false;
    *out = {e->image, e->linear ? e->view_linear : e->view_unorm, e->w, e->h, e->linear};
    return true;
}

bool redirect(const Texture* tex, uint32_t level, uint32_t layer, VkFormat format, Redirect* out) {
    if (level || layer || !rgba8(format)) return false;
    std::lock_guard lk(mu);
    const Entry* e = find(tex);
    if (!e) return false;
    out->view = e->linear ? e->view_linear : format == VK_FORMAT_R8G8B8A8_SRGB ? e->view_srgb : e->view_unorm;
    out->format = e->linear ? kLinear : format;
    out->w = e->w, out->h = e->h, out->scale = e->scale, out->x0 = e->cx, out->y0 = e->cy;
    return out->view != VK_NULL_HANDLE;
}

bool redirect_depth(const Texture* color, const Texture* depth, uint32_t level, uint32_t layer, VkFormat format,
                    VkImageView* view) {
    if (level || layer || !depth || !depth->image || depth->type != VK_IMAGE_TYPE_2D ||
        depth->samples != VK_SAMPLE_COUNT_1_BIT || !(depth->usage & VK_IMAGE_USAGE_TRANSFER_SRC_BIT) || !depth_aspects(format))
        return false;
    std::lock_guard lk(mu);
    const Entry* e = find(color);
    if (!e) return false;
    for (const Depth& d : depths)
        if (d.tex == depth && d.orig == depth->image && d.format == format && d.w == e->w && d.h == e->h) return *view = d.view, true;
    static VkFormat refused = VK_FORMAT_UNDEFINED;
    if (format == refused) return false;
    VkFormatProperties fp{};
    vkGetPhysicalDeviceFormatProperties(dev.physical, format, &fp);
    const VkFormatFeatureFlags need = VK_FORMAT_FEATURE_BLIT_SRC_BIT | VK_FORMAT_FEATURE_BLIT_DST_BIT |
                                      VK_FORMAT_FEATURE_DEPTH_STENCIL_ATTACHMENT_BIT;
    if ((fp.optimalTilingFeatures & need) != need) {
        refused = format;
        logf("vk: native size: depth format %d cannot be scaled here: its passes (the HUD's) at the game's size", (int)format);
        return false;
    }
    if (depths.size() >= 4) drop(depths.front()), depths.erase(depths.begin());
    Depth d;
    d.tex = depth, d.gpu = depth->gpu, d.orig = depth->image, d.format = format, d.w = e->w, d.h = e->h;
    VkImageCreateInfo ci{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
    ci.imageType = VK_IMAGE_TYPE_2D;
    ci.format = format;
    ci.extent = {d.w, d.h, 1};
    ci.mipLevels = ci.arrayLayers = 1;
    ci.samples = VK_SAMPLE_COUNT_1_BIT;
    ci.usage = VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
    if (!create_image(ci, d.image, d.alloc)) {
        refused = format;
        logf("vk: native size: no %ux%u depth image (video memory?): the HUD's passes at the game's size", d.w, d.h);
        return false;
    }
    VkImageViewCreateInfo vi{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
    vi.image = d.image;
    vi.viewType = VK_IMAGE_VIEW_TYPE_2D;
    vi.format = format;
    vi.subresourceRange = {depth_aspects(format), 0, 1, 0, 1};
    if (vkCreateImageView(dev.device, &vi, nullptr, &d.view) != VK_SUCCESS) {
        d.view = VK_NULL_HANDLE;
        drop(d);
        return false;
    }
    depths.push_back(d);
    gen.fetch_add(1, std::memory_order_relaxed);
    static int told;
    if (told++ < 2) logf("vk: native size: depth target %ux%u (format %d) drawn with the window at %ux%u", depth->width, depth->height,
                         (int)format, d.w, d.h);
    return *view = d.view, true;
}

void before_pass(VkCommandBuffer cmd, Texture* tex, const Texture* depth) {
    std::lock_guard lk(mu);
    Entry* e = find(tex);
    if (!e) return;
    if (e->orig_newer && !e->hires_newer) transfer(cmd, *e, true);
    e->orig_newer = false;
    e->hires_newer = true;
    if (!depth) return;
    for (Depth& d : depths) {
        if (d.tex != depth || d.orig != depth->image || d.w != e->w || d.h != e->h) continue;
        const VkImageAspectFlags aspects = depth_aspects(d.format);
        if (d.fresh) {
            VkImageMemoryBarrier2 b{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2};
            b.srcStageMask = b.dstStageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
            b.dstAccessMask = VK_ACCESS_2_MEMORY_READ_BIT | VK_ACCESS_2_MEMORY_WRITE_BIT;
            b.oldLayout = VK_IMAGE_LAYOUT_UNDEFINED;
            b.newLayout = VK_IMAGE_LAYOUT_GENERAL;
            b.srcQueueFamilyIndex = b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
            b.image = d.image;
            b.subresourceRange = {aspects, 0, 1, 0, 1};
            VkDependencyInfo di{VK_STRUCTURE_TYPE_DEPENDENCY_INFO};
            di.imageMemoryBarrierCount = 1;
            di.pImageMemoryBarriers = &b;
            vkCmdPipelineBarrier2(cmd, &di);
            d.fresh = false, d.orig_newer = true;
        }
        if (d.orig_newer) {   // (the game's depth under the crop, scaled: the pass tests against what the game's would)
            const int32_t sx1 = std::min<int32_t>(e->cx + (int32_t)e->cw, (int32_t)depth->width);
            const int32_t sy1 = std::min<int32_t>(e->cy + (int32_t)e->ch, (int32_t)depth->height);
            if (sx1 > e->cx && sy1 > e->cy) {
                VkImageBlit r{};
                r.srcSubresource = r.dstSubresource = {aspects, 0, 0, 1};
                r.srcOffsets[0] = {e->cx, e->cy, 0};
                r.srcOffsets[1] = {sx1, sy1, 1};
                r.dstOffsets[1] = {std::min<int32_t>((int32_t)std::lround((sx1 - e->cx) * e->scale), (int32_t)d.w),
                                   std::min<int32_t>((int32_t)std::lround((sy1 - e->cy) * e->scale), (int32_t)d.h), 1};
                barrier(cmd);
                vkCmdBlitImage(cmd, depth->image, VK_IMAGE_LAYOUT_GENERAL, d.image, VK_IMAGE_LAYOUT_GENERAL, 1, &r,
                               VK_FILTER_NEAREST);
                barrier(cmd);
            }
            d.orig_newer = false;
        }
        break;
    }
}

void writing_image(bool on) { writing = on; }

void written(const Texture* tex) {
    if (writing || entries.empty()) return;
    std::lock_guard lk(mu);
    for (Depth& d : depths)
        if (d.tex == tex) d.orig_newer = true;
    if (Entry* e = find(tex)) {
        if (e->hires_newer) {   // (both written: the image's picture first, the game's write over it)
            static int told;
            if (told++ < 4) logf("vk: native size: the window texture written outside its passes after them: the image taken back first");
        }
        e->orig_newer = true;
    }
}

bool before_sample(VkCommandBuffer cmd, const Texture* tex) {
    if (entries.empty()) return false;
    std::lock_guard lk(mu);
    Entry* e = find(tex);
    if (!e || !e->hires_newer) return false;
    end_pass(cmd);
    transfer(cmd, *e, false);
    e->hires_newer = false;
    return true;
}

bool scene_before_tonemap(VkCommandBuffer cmd, uint64_t program, Texture* t) {
    if (program != 0x5be22000a0782116ull || !t || !t->image || t->format != VK_FORMAT_B10G11R11_UFLOAT_PACK32 || !hdr_active() ||
        hs.failed || !pipes() || !hdr_pipe.pipe)
        return false;
    if (hs.w != t->width || hs.h != t->height) {
        if (hs.before) retire(hs.before, hs.alloc, {hs.before_view});
        hs.before = VK_NULL_HANDLE, hs.before_view = VK_NULL_HANDLE, hs.w = hs.h = 0;
        VkImageCreateInfo ci{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
        ci.imageType = VK_IMAGE_TYPE_2D;
        ci.format = t->format;
        ci.extent = {t->width, t->height, 1};
        ci.mipLevels = ci.arrayLayers = 1;
        ci.samples = VK_SAMPLE_COUNT_1_BIT;
        ci.usage = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
        if (!create_image(ci, hs.before, hs.alloc) || !(hs.before_view = make_view(hs.before, t->format, VK_IMAGE_USAGE_SAMPLED_BIT))) {
            hs.failed = true;
            logf("vk: native HDR: no copy of the scene (%ux%u): HDR shows the game's graded picture", t->width, t->height);
            return false;
        }
        hs.w = t->width, hs.h = t->height, hs.format = t->format;
        to_general(cmd, hs.before);
    }
    end_pass(cmd);
    barrier(cmd);
    VkImageCopy r{};
    r.srcSubresource = r.dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
    r.extent = {hs.w, hs.h, 1};
    vkCmdCopyImage(cmd, t->image, VK_IMAGE_LAYOUT_GENERAL, hs.before, VK_IMAGE_LAYOUT_GENERAL, 1, &r);
    barrier(cmd);
    hs.frame = texture_frame_no();
    return true;
}

bool scene_upgrade(VkCommandBuffer cmd, Texture* t) {
    if (!t || !hdr_active() || hs.failed || !hs.before || hs.frame != texture_frame_no() || t->width != hs.w ||
        t->height != hs.h || t->format != hs.format || !hdr_pipe.pipe)
        return false;
    if (!hs.stats) {
        VkImageCreateInfo ci{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
        ci.imageType = VK_IMAGE_TYPE_2D;
        ci.format = VK_FORMAT_R32_SINT;
        ci.extent = {4, 1, 1};
        ci.mipLevels = ci.arrayLayers = 1;
        ci.samples = VK_SAMPLE_COUNT_1_BIT;
        ci.usage = VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
        if (!create_image(ci, hs.stats, hs.stats_alloc) ||
            !(hs.stats_view = make_view(hs.stats, VK_FORMAT_R32_SINT, VK_IMAGE_USAGE_STORAGE_BIT))) {
            hs.failed = true;
            logf("vk: native HDR: no statistics image: HDR shows the game's graded picture");
            return false;
        }
    }
    if (hs.scene != t->image) {
        VkFormatProperties fp{};
        vkGetPhysicalDeviceFormatProperties(dev.physical, t->format, &fp);
        if (!(fp.optimalTilingFeatures & VK_FORMAT_FEATURE_STORAGE_IMAGE_BIT) || !(t->usage & VK_IMAGE_USAGE_STORAGE_BIT)) {
            hs.failed = true;
            logf("vk: native HDR: the scene's format cannot be written by a compute pass here: HDR shows the game's graded picture");
            return false;
        }
        if (hs.scene_storage) retire(VK_NULL_HANDLE, nullptr, {hs.scene_storage});
        hs.scene_storage = make_view(t->image, t->format, VK_IMAGE_USAGE_STORAGE_BIT);
        hs.scene = t->image;
        if (!hs.scene_storage) {
            hs.failed = true;
            logf("vk: native HDR: no storage view of the scene: HDR shows the game's graded picture");
            return false;
        }
    }
    end_pass(cmd);
    if (!hs.stats_cleared) {
        to_general(cmd, hs.stats);
        const VkClearColorValue zero{};
        const VkImageSubresourceRange range{VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
        vkCmdClearColorImage(cmd, hs.stats, VK_IMAGE_LAYOUT_GENERAL, &zero, 1, &range);
        hs.stats_cleared = true;
    }
    barrier(cmd);
    const LsSettings& s = settings_now();
    struct { int32_t size[2]; int32_t mode; float peak, rate, knee, pad0, pad1; } pc{
        {(int32_t)hs.w, (int32_t)hs.h}, 0, std::max(1.5f, (float)s.hdr_peak_brightness / (float)std::max(s.hdr_paper_white, 1)), 0.08f, 0.75f, 0, 0};
    const auto go = [&](int mode, uint32_t gx, uint32_t gy) {
        pc.mode = mode;
        run(cmd, hdr_pipe, {{hs.before_view, nearest_sampler}, {hs.scene_storage, VK_NULL_HANDLE}, {hs.stats_view, VK_NULL_HANDLE}}, gx, gy,
            &pc, sizeof pc);
        barrier(cmd);
    };
    go(0, 8, 5);   // (the 64 x 36 grid)
    go(1, 1, 1);
    go(2, (hs.w + 7) / 8, (hs.h + 7) / 8);
    static int told;
    if (told++ < 2)
        logf("vk: native HDR: the scene %ux%u given its highlights before Copy (paper white %d nits, peak %d nits)", hs.w, hs.h,
             s.hdr_paper_white, s.hdr_peak_brightness);
    return true;
}

}  // namespace kirby_native
}  // namespace mkwvk
