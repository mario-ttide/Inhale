// (inhale) Stereoscopic 3D on a LeiaSR display (Acer SpatialLabs, Samsung Odyssey 3D and the other Simulated Reality
// displays): the two eyes woven for the display's lenses and the viewer's eyes by the SR runtime's weaver. kirby_stereo.h
// says the order of the calls; docs/design.md, "stereoscopic 3D", why it is done so.
//
// The runtime is not shipped here: it is the one the display's software installs (SimulatedRealityCore.dll,
// SimulatedRealityDirectX.dll and what they load, in its Platform\bin folder), loaded at the first use. Its weavers are
// DirectX ones, so a D3D11 device is made on the GPU Vulkan runs on, and two textures are shared between them: the eyes
// side by side (Vulkan writes, the weaver reads) and the woven picture (the weaver writes, Vulkan reads). The runtime's API is
// C++ (MSVC's ABI): its exported members are called by their decorated names, the object's `this` first, as the display
// maker's own viewer calls them (SRContext::create(5), PredictingDX11Weaver(context, device, device context, width, height,
// window), setLatency, SRContext::initialize; each frame: the eyes into getFrameBuffer's texture, weave(width, height, x, y)
// into the render target bound).
#include "kirby_stereo.h"

#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>
#include <algorithm>

#include "vk_internal.h"

#ifdef _WIN32
#include <windows.h>
#include <tlhelp32.h>
#include <d3d11.h>
#include <dxgi1_2.h>
#endif
#include "vk_work.h"   // (after the others: its commands go through the recorder, in order with the barriers around them)

namespace mkwvk {
#ifdef _WIN32
HWND app_window();   // (vk_main.cpp: the game's window)
#endif
namespace kirby_stereo {

bool ext_memory_win32 = false;

#ifndef _WIN32
bool leia_prepare(uint32_t, uint32_t) { return false; }
bool leia_running() { return false; }
bool leia_record_input(VkCommandBuffer) { return false; }
bool leia_weave() { return false; }
bool leia_record_output(VkCommandBuffer) { return false; }
VkImage leia_woven(uint32_t*, uint32_t*) { return VK_NULL_HANDLE; }
const char* leia_status() { return "LeiaSR displays are Windows only"; }
void leia_shutdown() {}
#else

namespace {

// ---- the runtime's entry points (decorated names: MSVC x64) ----
using FnCreateContext = void* (*)(int network_mode);
using FnContext = void (*)(void* context);
using FnWeaverMake = void* (*)(void* self, void* context, ID3D11Device*, ID3D11DeviceContext*, unsigned w, unsigned h, HWND);
using FnWeaverEnd = void (*)(void* self);
using FnWeave = void (*)(void* self, unsigned w, unsigned h, unsigned x, unsigned y);
using FnCanWeave = bool (*)(void* self);
using FnFrameBuffer = ID3D11RenderTargetView* (*)(void* self);
using FnSetLatency = void (*)(void* self, uint64_t microseconds);

struct Runtime {
    HMODULE core = nullptr, dx = nullptr;
    FnCreateContext create = nullptr;
    FnContext initialize = nullptr, destroy = nullptr;
    FnWeaverMake weaver_make = nullptr;
    FnWeaverEnd weaver_end = nullptr;
    FnWeave weave = nullptr;
    FnCanWeave can_weave = nullptr;
    FnFrameBuffer frame_buffer = nullptr;
    FnSetLatency set_latency = nullptr;
    std::string folder;
} rt;

enum State { kIdle, kFailed, kRunning };
State state = kIdle;
std::string status = "not started";
std::string failed_why;
void* context = nullptr;
void* weaver = nullptr;   // (the weaver's object: ours to hold, its constructor's to fill)
alignas(16) unsigned char weaver_store[256];

ID3D11Device* d3d = nullptr;
ID3D11DeviceContext* d3c = nullptr;
ID3D11Query* done_query = nullptr;

/// a texture both APIs see: made by D3D11 (shared by an NT handle), imported by Vulkan
struct Shared {
    ID3D11Texture2D* tex = nullptr;
    ID3D11RenderTargetView* rtv = nullptr;
    HANDLE handle = nullptr;
    VkImage image = VK_NULL_HANDLE;
    VkDeviceMemory memory = VK_NULL_HANDLE;
    uint32_t w = 0, h = 0;
    bool fresh = true;   // (its Vulkan layout still undefined)
};
Shared in, out;
uint32_t in_w = 0, in_h = 0;           // (the weaver's frame buffer: the eyes side by side)
ID3D11Texture2D* weaver_fb = nullptr;  // (its texture: getFrameBuffer's)
// (the woven picture, Vulkan's own, rows flipped to the window texture's order: the present flips them back)
VkImage woven = VK_NULL_HANDLE;
VmaAllocation woven_alloc = nullptr;
uint32_t woven_w = 0, woven_h = 0;
bool woven_now = false;   // (woven at this present: leia_woven takes it)
bool woven_fresh = true;  // (its layout still undefined)
HWND weaver_window = nullptr;

void fail(const char* why) {
    if (state != kFailed) logf("stereo: LeiaSR: %s", why);
    state = kFailed;
    failed_why = why;
    status = why;
}

std::wstring widen(const std::string& s) {
    if (s.empty()) return {};
    const int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), nullptr, 0);
    std::wstring w((size_t)n, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), w.data(), n);
    return w;
}

/// a DLL of the runtime's folder, its own dependencies from there (the runtime's C++ libraries)
HMODULE load_from(const std::string& folder, const char* name) {
    const std::string path = folder.empty() ? std::string(name) : folder + "\\" + name;
    return LoadLibraryExW(widen(path).c_str(), nullptr, folder.empty() ? 0 : LOAD_WITH_ALTERED_SEARCH_PATH);
}

bool file_exists(const std::string& path) {
    const DWORD a = GetFileAttributesW(widen(path).c_str());
    return a != INVALID_FILE_ATTRIBUTES && !(a & FILE_ATTRIBUTE_DIRECTORY);
}

/// The runtime's folder: INHALE_LEIASR_PATH, then where the displays' software installs it, then the DLL search path ("")
std::string find_runtime() {
    if (const char* e = getenv("INHALE_LEIASR_PATH"); e && *e) return e;
    std::string pf = "C:\\Program Files";
    {
        wchar_t buf[MAX_PATH];
        const DWORD n = GetEnvironmentVariableW(L"ProgramW6432", buf, MAX_PATH);
        if (n && n < MAX_PATH) {
            char u[MAX_PATH * 3];
            const int k = WideCharToMultiByte(CP_UTF8, 0, buf, (int)n, u, sizeof u, nullptr, nullptr);
            if (k > 0) pf.assign(u, (size_t)k);
        }
    }
    const char* places[] = {"\\Acer\\SpatialLabs\\Platform\\bin", "\\Simulated Reality\\Platform\\bin",
                            "\\LeiaSR\\Platform\\bin", "\\Leia Inc\\LeiaSR\\Platform\\bin",
                            "\\Samsung\\Odyssey 3D\\Platform\\bin", "\\Samsung\\Odyssey 3D Hub\\Platform\\bin"};
    for (const char* p : places)
        if (file_exists(pf + p + "\\SimulatedRealityDirectX.dll")) return pf + p;
    return "";
}

bool process_running(const wchar_t* exe) {
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE) return true;   // (not known: the runtime says)
    PROCESSENTRY32W e{sizeof e};
    bool found = false;
    for (BOOL ok = Process32FirstW(snap, &e); ok && !found; ok = Process32NextW(snap, &e)) found = !_wcsicmp(e.szExeFile, exe);
    CloseHandle(snap);
    return found;
}

template <class T>
bool sym(HMODULE m, const char* name, T& out) {
    out = reinterpret_cast<T>(reinterpret_cast<void*>(GetProcAddress(m, name)));
    return out != nullptr;
}

bool load_runtime() {
    rt.folder = find_runtime();
    rt.core = load_from(rt.folder, "SimulatedRealityCore.dll");
    rt.dx = rt.core ? load_from(rt.folder, "SimulatedRealityDirectX.dll") : nullptr;
    if (!rt.core || !rt.dx) {
        fail("the LeiaSR runtime was not found (install the display's software, or set INHALE_LEIASR_PATH)");
        return false;
    }
    bool ok = sym(rt.core, "?create@SRContext@SR@@SAPEAV12@W4NetworkMode@12@@Z", rt.create) &&
              sym(rt.core, "?initialize@SRContext@SR@@QEAAXXZ", rt.initialize) &&
              sym(rt.core, "?deleteSRContext@SRContext@SR@@SAXPEAV12@@Z", rt.destroy) &&
              sym(rt.dx, "??0PredictingDX11Weaver@SR@@QEAA@AEAVSRContext@1@PEAUID3D11Device@@PEAUID3D11DeviceContext@@IIPEAUHWND__@@@Z",
                  rt.weaver_make) &&
              sym(rt.dx, "??1PredictingDX11Weaver@SR@@QEAA@XZ", rt.weaver_end) &&
              sym(rt.dx, "?weave@DX11WeaverBase@SR@@QEAAXIIII@Z", rt.weave) &&
              sym(rt.dx, "?canWeave@DX11WeaverBase@SR@@QEAA_NXZ", rt.can_weave) &&
              sym(rt.dx, "?getFrameBuffer@DX11WeaverBase@SR@@QEAAPEAUID3D11RenderTargetView@@XZ", rt.frame_buffer);
    sym(rt.dx, "?setLatency@PredictingDX11Weaver@SR@@QEAAX_K@Z", rt.set_latency);   // (optional)
    if (!ok) {
        fail("the LeiaSR runtime found is not one this build knows (its DirectX 11 weaver's entry points are missing)");
        return false;
    }
    logf("stereo: LeiaSR: the runtime from %s", rt.folder.empty() ? "the DLL search path" : rt.folder.c_str());
    return true;
}

// ---- the runtime's C++ exceptions (it throws SR::ServerNotAvailableException and others when the service or the display
// is not there): caught here around its calls, which this build's C++ cannot catch, and the call given up ----
thread_local bool guard_on = false;
thread_local void* guard_jump[5];

/// whether the MSVC C++ exception record's thrown type is one of SR's (".?AV...@SR@@")
bool sr_exception(const EXCEPTION_RECORD* r) {
    if (r->ExceptionCode != 0xE06D7363u || r->NumberParameters < 4) return false;
    const uintptr_t base = (uintptr_t)r->ExceptionInformation[3];
    const uintptr_t info = (uintptr_t)r->ExceptionInformation[2];
    if (!base || !info) return false;
    const int32_t* ti = reinterpret_cast<const int32_t*>(info);
    const int32_t* cta = reinterpret_cast<const int32_t*>(base + (uint32_t)ti[3]);
    const int n = cta[0];
    for (int i = 0; i < n && i < 16; i++) {
        const int32_t* ct = reinterpret_cast<const int32_t*>(base + (uint32_t)cta[1 + i]);
        const char* name = reinterpret_cast<const char*>(base + (uint32_t)ct[1] + 16);
        if (strstr(name, "@SR@@")) return true;
    }
    return false;
}

[[noreturn]] void guard_landing() { __builtin_longjmp(guard_jump, 1); }

LONG CALLBACK guard_handler(EXCEPTION_POINTERS* e) {
    if (!guard_on || !sr_exception(e->ExceptionRecord)) return EXCEPTION_CONTINUE_SEARCH;
    guard_on = false;
    // (resumed in guard_landing, below the frames the throw left, which jumps back to guarded's)
    CONTEXT* c = e->ContextRecord;
    c->Rsp = ((c->Rsp - 0x200) & ~(DWORD64)15) - 8;
    c->Rip = (DWORD64)(uintptr_t)&guard_landing;
    return EXCEPTION_CONTINUE_EXECUTION;
}

/// f() run with SR's exceptions caught: false when one was thrown (what it held is left: the runtime is not used again)
template <class F>
[[gnu::noinline]] bool guarded(F&& f) {
    static PVOID handler = AddVectoredExceptionHandler(1, guard_handler);
    (void)handler;
    if (__builtin_setjmp(guard_jump)) {
        guard_on = false;
        return false;
    }
    guard_on = true;
    f();
    guard_on = false;
    return true;
}

// ---- D3D11 on Vulkan's GPU ----
bool make_device() {
    VkPhysicalDeviceIDProperties idp{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ID_PROPERTIES};
    VkPhysicalDeviceProperties2 p2{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2, &idp};
    vkGetPhysicalDeviceProperties2(dev.physical, &p2);
    HMODULE dxgi = LoadLibraryW(L"dxgi.dll");
    HMODULE d3d11 = LoadLibraryW(L"d3d11.dll");
    using FnFactory = HRESULT(WINAPI*)(REFIID, void**);
    FnFactory make_factory = nullptr;
    PFN_D3D11_CREATE_DEVICE make_device_fn = nullptr;
    if (!dxgi || !d3d11 || !sym(dxgi, "CreateDXGIFactory1", make_factory) || !sym(d3d11, "D3D11CreateDevice", make_device_fn)) {
        fail("Direct3D 11 is not available");
        return false;
    }
    IDXGIFactory1* factory = nullptr;
    if (FAILED(make_factory(__uuidof(IDXGIFactory1), (void**)&factory))) {
        fail("Direct3D 11 is not available (DXGI)");
        return false;
    }
    IDXGIAdapter1* adapter = nullptr;
    for (UINT i = 0; factory->EnumAdapters1(i, &adapter) != DXGI_ERROR_NOT_FOUND; i++) {
        DXGI_ADAPTER_DESC1 d;
        if (SUCCEEDED(adapter->GetDesc1(&d)) && idp.deviceLUIDValid &&
            !std::memcmp(&d.AdapterLuid, idp.deviceLUID, sizeof d.AdapterLuid))
            break;
        adapter->Release();
        adapter = nullptr;
    }
    factory->Release();
    if (!adapter) {
        fail("the GPU Vulkan runs on was not found for Direct3D 11");
        return false;
    }
    const D3D_FEATURE_LEVEL levels[] = {D3D_FEATURE_LEVEL_11_1, D3D_FEATURE_LEVEL_11_0};
    HRESULT hr = make_device_fn(adapter, D3D_DRIVER_TYPE_UNKNOWN, nullptr, D3D11_CREATE_DEVICE_BGRA_SUPPORT, levels, 2,
                                D3D11_SDK_VERSION, &d3d, nullptr, &d3c);
    adapter->Release();
    if (FAILED(hr) || !d3d) {
        fail("no Direct3D 11 device was made");
        return false;
    }
    D3D11_QUERY_DESC qd{D3D11_QUERY_EVENT, 0};
    if (FAILED(d3d->CreateQuery(&qd, &done_query))) {
        fail("no Direct3D 11 query was made");
        return false;
    }
    return true;
}

VkFormat vk_format_of(DXGI_FORMAT f) {
    switch (f) {   // (the bytes as they are: an sRGB texture is written through its UNORM twin, nothing converted)
    case DXGI_FORMAT_R8G8B8A8_UNORM:
    case DXGI_FORMAT_R8G8B8A8_UNORM_SRGB:
    case DXGI_FORMAT_R8G8B8A8_TYPELESS: return VK_FORMAT_R8G8B8A8_UNORM;
    case DXGI_FORMAT_B8G8R8A8_UNORM:
    case DXGI_FORMAT_B8G8R8A8_UNORM_SRGB:
    case DXGI_FORMAT_B8G8R8A8_TYPELESS: return VK_FORMAT_B8G8R8A8_UNORM;
    case DXGI_FORMAT_R10G10B10A2_UNORM: return VK_FORMAT_A2B10G10R10_UNORM_PACK32;
    case DXGI_FORMAT_R16G16B16A16_FLOAT: return VK_FORMAT_R16G16B16A16_SFLOAT;
    default: return VK_FORMAT_UNDEFINED;
    }
}

// (a shared texture let go (the window's size changed): destroyed some presents later, when no recording uses it)
struct Dead {
    Shared s;
    uint64_t at;
};
std::vector<Dead> graveyard;
uint64_t prepares = 0;
void bury(Shared& s) {
    if (s.image || s.tex) graveyard.push_back({s, prepares});
    s = {};
}
void destroy(Shared& s) {
    if (s.image) vkDestroyImage(dev.device, s.image, nullptr);
    if (s.memory) vkFreeMemory(dev.device, s.memory, nullptr);
    if (s.rtv) s.rtv->Release();
    if (s.tex) s.tex->Release();
    if (s.handle) CloseHandle(s.handle);
    s = {};
}
void drop(Shared& s) { destroy(s); }   // (one never used yet)

/// a shared texture of w x h in format f (rt: the weave's render target)
bool make_shared(Shared& s, uint32_t w, uint32_t h, DXGI_FORMAT f, bool rt) {
    bury(s);
    const VkFormat vf = vk_format_of(f);
    if (vf == VK_FORMAT_UNDEFINED) return false;
    D3D11_TEXTURE2D_DESC td{};
    td.Width = w, td.Height = h, td.MipLevels = 1, td.ArraySize = 1, td.Format = f;
    td.SampleDesc.Count = 1, td.Usage = D3D11_USAGE_DEFAULT;
    td.BindFlags = D3D11_BIND_SHADER_RESOURCE | (rt ? D3D11_BIND_RENDER_TARGET : 0);
    td.MiscFlags = D3D11_RESOURCE_MISC_SHARED_NTHANDLE | D3D11_RESOURCE_MISC_SHARED;
    if (FAILED(d3d->CreateTexture2D(&td, nullptr, &s.tex))) return false;
    IDXGIResource1* res = nullptr;
    if (FAILED(s.tex->QueryInterface(__uuidof(IDXGIResource1), (void**)&res))) return drop(s), false;
    const HRESULT hr = res->CreateSharedHandle(nullptr, DXGI_SHARED_RESOURCE_READ | DXGI_SHARED_RESOURCE_WRITE, nullptr, &s.handle);
    res->Release();
    if (FAILED(hr)) return drop(s), false;
    if (rt && FAILED(d3d->CreateRenderTargetView(s.tex, nullptr, &s.rtv))) return drop(s), false;

    VkExternalMemoryImageCreateInfo ext{VK_STRUCTURE_TYPE_EXTERNAL_MEMORY_IMAGE_CREATE_INFO};
    ext.handleTypes = VK_EXTERNAL_MEMORY_HANDLE_TYPE_D3D11_TEXTURE_BIT;
    VkImageCreateInfo ci{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO, &ext};
    ci.imageType = VK_IMAGE_TYPE_2D, ci.format = vf, ci.extent = {w, h, 1}, ci.mipLevels = 1, ci.arrayLayers = 1;
    ci.samples = VK_SAMPLE_COUNT_1_BIT, ci.tiling = VK_IMAGE_TILING_OPTIMAL;
    ci.usage = VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
    ci.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    if (vkCreateImage(dev.device, &ci, nullptr, &s.image) != VK_SUCCESS) return drop(s), false;
    VkMemoryRequirements mr;
    vkGetImageMemoryRequirements(dev.device, s.image, &mr);
    VkPhysicalDeviceMemoryProperties mp;
    vkGetPhysicalDeviceMemoryProperties(dev.physical, &mp);
    uint32_t type = UINT32_MAX;
    for (uint32_t i = 0; i < mp.memoryTypeCount && type == UINT32_MAX; i++)
        if ((mr.memoryTypeBits & (1u << i)) && (mp.memoryTypes[i].propertyFlags & VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT)) type = i;
    for (uint32_t i = 0; i < mp.memoryTypeCount && type == UINT32_MAX; i++)
        if (mr.memoryTypeBits & (1u << i)) type = i;
    if (type == UINT32_MAX) return drop(s), false;
    VkMemoryDedicatedAllocateInfo ded{VK_STRUCTURE_TYPE_MEMORY_DEDICATED_ALLOCATE_INFO};
    ded.image = s.image;
    VkImportMemoryWin32HandleInfoKHR imp{VK_STRUCTURE_TYPE_IMPORT_MEMORY_WIN32_HANDLE_INFO_KHR, &ded};
    imp.handleType = VK_EXTERNAL_MEMORY_HANDLE_TYPE_D3D11_TEXTURE_BIT;
    imp.handle = s.handle;
    VkMemoryAllocateInfo ai{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, &imp};
    ai.allocationSize = mr.size, ai.memoryTypeIndex = type;
    if (vkAllocateMemory(dev.device, &ai, nullptr, &s.memory) != VK_SUCCESS) return drop(s), false;
    if (vkBindImageMemory(dev.device, s.image, s.memory, 0) != VK_SUCCESS) return drop(s), false;
    s.w = w, s.h = h, s.fresh = true;
    return true;
}

void barrier(VkCommandBuffer cmd, VkImage image, VkImageLayout from, uint32_t src_family, uint32_t dst_family) {
    VkImageMemoryBarrier2 b{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2};
    b.srcStageMask = b.dstStageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
    b.srcAccessMask = VK_ACCESS_2_MEMORY_WRITE_BIT;
    b.dstAccessMask = VK_ACCESS_2_MEMORY_READ_BIT | VK_ACCESS_2_MEMORY_WRITE_BIT;
    b.oldLayout = from, b.newLayout = VK_IMAGE_LAYOUT_GENERAL;
    b.srcQueueFamilyIndex = src_family, b.dstQueueFamilyIndex = dst_family;
    b.image = image;
    b.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    VkDependencyInfo d{VK_STRUCTURE_TYPE_DEPENDENCY_INFO};
    d.imageMemoryBarrierCount = 1, d.pImageMemoryBarriers = &b;
    vkCmdPipelineBarrier2(cmd, &d);
}
/// the shared image taken from D3D11's side (its first use: from undefined)
void acquire(VkCommandBuffer cmd, Shared& s) {
    barrier(cmd, s.image, s.fresh ? VK_IMAGE_LAYOUT_UNDEFINED : VK_IMAGE_LAYOUT_GENERAL,
            s.fresh ? VK_QUEUE_FAMILY_IGNORED : VK_QUEUE_FAMILY_EXTERNAL, s.fresh ? VK_QUEUE_FAMILY_IGNORED : dev.queue_family);
    s.fresh = false;
}
/// given back to D3D11's side
void release(VkCommandBuffer cmd, Shared& s) {
    barrier(cmd, s.image, VK_IMAGE_LAYOUT_GENERAL, dev.queue_family, VK_QUEUE_FAMILY_EXTERNAL);
}

void drop_weaver() {
    if (weaver && rt.weaver_end) guarded([] { rt.weaver_end(weaver); });
    weaver = nullptr;
    if (weaver_fb) weaver_fb->Release(), weaver_fb = nullptr;
    in_w = in_h = 0;
}

/// The weaver for an input of w x h (the eyes side by side) on this window, and the context's start
bool make_weaver(uint32_t w, uint32_t h, HWND window) {
    drop_weaver();
    std::memset(weaver_store, 0, sizeof weaver_store);
    void* made = nullptr;
    const bool ok = guarded([&] {
        made = rt.weaver_make(weaver_store, context, d3d, d3c, w, h, window);
        if (rt.set_latency) rt.set_latency(weaver_store, 40000);   // (as the display maker's viewer: 40 ms)
    });
    if (!ok || !made) {
        fail("the LeiaSR weaver was not made (the display not connected, or its service not ready)");
        return false;
    }
    weaver = weaver_store;
    static bool initialized = false;
    if (!initialized) {
        if (!guarded([] { rt.initialize(context); })) {
            fail("the LeiaSR context did not start");
            return false;
        }
        initialized = true;
    }
    ID3D11RenderTargetView* fb = nullptr;
    guarded([&] { fb = rt.frame_buffer(weaver); });
    if (!fb) {
        fail("the LeiaSR weaver has no frame buffer");
        return false;
    }
    ID3D11Resource* r = nullptr;
    fb->GetResource(&r);
    if (!r || FAILED(r->QueryInterface(__uuidof(ID3D11Texture2D), (void**)&weaver_fb))) {
        if (r) r->Release();
        fail("the LeiaSR weaver's frame buffer is not a texture");
        return false;
    }
    r->Release();
    D3D11_TEXTURE2D_DESC fd;
    weaver_fb->GetDesc(&fd);
    // (the eyes' texture in the frame buffer's format and size: one copy into it a frame)
    if (!make_shared(in, fd.Width, fd.Height, fd.Format, false)) {
        fail("the eyes' shared texture was not made (format or external memory)");
        return false;
    }
    in_w = fd.Width, in_h = fd.Height;
    weaver_window = window;
    logf("stereo: LeiaSR: the weaver runs: its input %ux%u (format %d), the window %p", in_w, in_h, (int)fd.Format, (void*)window);
    return true;
}

}  // namespace

bool leia_prepare(uint32_t eye_w, uint32_t eye_h) {
    if (state == kFailed) return false;
    prepares++;
    for (size_t i = 0; i < graveyard.size();)
        if (prepares - graveyard[i].at > 8) destroy(graveyard[i].s), graveyard.erase(graveyard.begin() + (ptrdiff_t)i);
        else i++;
    const HWND window = app_window();
    if (!window || dev.offscreen || !dev.swap_extent.width || !dev.swap_extent.height) {
        status = "no window";
        return false;
    }
    if (!ext_memory_win32) {
        fail("the GPU's driver does not share images with Direct3D (VK_KHR_external_memory_win32)");
        return false;
    }
    if (state == kIdle) {
        status = "starting";
        if (!rt.core && !load_runtime()) return false;
        // (the service not running: not failed, it may be started; looked for again every 10 s or so)
        static uint64_t looked = 0;
        if (looked && prepares - looked < 600) return false;
        looked = prepares;
        if (!process_running(L"SRService.exe")) {
            status = "the LeiaSR service (SRService) is not running";
            return false;
        }
        if (!d3d && !make_device()) return false;
        void* c = nullptr;
        if (!guarded([&] { c = rt.create(5); }) || !c) {   // (NetworkMode 5, as the display maker's viewer)
            status = "the LeiaSR service did not answer";
            return false;
        }
        context = c;
        state = kRunning;
    }
    // (the weaver's input: the eyes side by side at their size)
    const uint32_t w = std::min<uint32_t>(2 * eye_w, 16384), h = std::min<uint32_t>(eye_h, 16384);
    static uint32_t made_w = 0, made_h = 0;
    if (!weaver || weaver_window != window || w != made_w || h != made_h) {
        if (!make_weaver(w, h, window)) return false;
        made_w = w, made_h = h;
    }
    const uint32_t ow = dev.swap_extent.width, oh = dev.swap_extent.height;
    if (out.w != ow || out.h != oh) {
        if (!make_shared(out, ow, oh, DXGI_FORMAT_R8G8B8A8_UNORM, true)) {
            fail("the woven picture's shared texture was not made");
            return false;
        }
        if (woven) destroy_image_later(woven, woven_alloc), woven = VK_NULL_HANDLE, woven_alloc = nullptr;
        VkImageCreateInfo ci{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
        ci.imageType = VK_IMAGE_TYPE_2D, ci.format = VK_FORMAT_R8G8B8A8_UNORM, ci.extent = {ow, oh, 1}, ci.mipLevels = 1;
        ci.arrayLayers = 1, ci.samples = VK_SAMPLE_COUNT_1_BIT, ci.tiling = VK_IMAGE_TILING_OPTIMAL;
        ci.usage = VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
        ci.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
        if (!create_image(ci, woven, woven_alloc)) {
            woven = VK_NULL_HANDLE;
            fail("the woven picture's image was not made");
            return false;
        }
        woven_w = ow, woven_h = oh;
        woven_fresh = true;
    }
    status = "running";
    return true;
}

bool leia_running() { return state == kRunning && weaver; }

bool leia_record_input(VkCommandBuffer cmd) {
    VkImage eyes[2];
    int r[4];
    if (!leia_running() || !in.image || !shown_eyes(eyes, r)) return false;
    acquire(cmd, in);
    // (each eye's shown rectangle into its half; rows flipped from the window texture's order (a lower-left origin) to
    // Direct3D's, top first)
    const bool flip = host && host->origin_lower_left();
    for (int e = 0; e < 2; e++) {
        VkImageBlit b{};
        b.srcSubresource = b.dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
        b.srcOffsets[0] = {r[0], r[1], 0};
        b.srcOffsets[1] = {r[0] + r[2], r[1] + r[3], 1};
        if (flip) std::swap(b.srcOffsets[0].y, b.srcOffsets[1].y);
        const int half = (int)in.w / 2;
        b.dstOffsets[0] = {e * half, 0, 0};
        b.dstOffsets[1] = {e ? (int)in.w : half, (int)in.h, 1};
        vkCmdBlitImage(cmd, eyes[e], VK_IMAGE_LAYOUT_GENERAL, in.image, VK_IMAGE_LAYOUT_GENERAL, 1, &b, VK_FILTER_LINEAR);
    }
    release(cmd, in);
    return true;
}

bool leia_weave() {
    if (!leia_running() || !in.tex || !out.rtv || !weaver_fb) return false;
    d3c->CopyResource(weaver_fb, in.tex);
    d3c->OMSetRenderTargets(1, &out.rtv, nullptr);
    D3D11_VIEWPORT vp{0, 0, (float)out.w, (float)out.h, 0, 1};
    d3c->RSSetViewports(1, &vp);
    if (!guarded([] { rt.weave(weaver, out.w, out.h, 0, 0); })) {
        fail("the LeiaSR weave failed");
        return false;
    }
    ID3D11RenderTargetView* none = nullptr;
    d3c->OMSetRenderTargets(1, &none, nullptr);
    d3c->End(done_query);
    d3c->Flush();
    // (done before Vulkan reads it: the GPU's work of a frame's last millisecond, waited for here)
    const auto t0 = GetTickCount64();
    BOOL done = FALSE;
    while (d3c->GetData(done_query, &done, sizeof done, 0) == S_FALSE || !done) {
        if (GetTickCount64() - t0 > 500) {
            fail("the LeiaSR weave did not finish");
            return false;
        }
        SwitchToThread();
    }
    return true;
}

bool leia_record_output(VkCommandBuffer cmd) {
    if (!leia_running() || !out.image || !woven) return false;
    acquire(cmd, out);
    if (woven_fresh) {
        VkImageMemoryBarrier2 b{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2};
        b.srcStageMask = b.dstStageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
        b.dstAccessMask = VK_ACCESS_2_MEMORY_READ_BIT | VK_ACCESS_2_MEMORY_WRITE_BIT;
        b.oldLayout = VK_IMAGE_LAYOUT_UNDEFINED, b.newLayout = VK_IMAGE_LAYOUT_GENERAL;
        b.srcQueueFamilyIndex = b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        b.image = woven;
        b.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
        VkDependencyInfo d{VK_STRUCTURE_TYPE_DEPENDENCY_INFO};
        d.imageMemoryBarrierCount = 1, d.pImageMemoryBarriers = &b;
        vkCmdPipelineBarrier2(cmd, &d);
        woven_fresh = false;
    }
    // (1:1, its rows in the window texture's order: the present's blit flips them back)
    VkImageBlit b{};
    b.srcSubresource = b.dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
    b.srcOffsets[1] = {(int)out.w, (int)out.h, 1};
    b.dstOffsets[1] = {(int)woven_w, (int)woven_h, 1};
    if (host && host->origin_lower_left()) std::swap(b.dstOffsets[0].y, b.dstOffsets[1].y);
    vkCmdBlitImage(cmd, out.image, VK_IMAGE_LAYOUT_GENERAL, woven, VK_IMAGE_LAYOUT_GENERAL, 1, &b, VK_FILTER_NEAREST);
    release(cmd, out);
    woven_now = true;
    return true;
}

VkImage leia_woven(uint32_t* w, uint32_t* h) {
    if (!woven_now || !woven) return VK_NULL_HANDLE;
    woven_now = false;
    static int64_t shown_n = 0;
    if (++shown_n == 1 || shown_n % 1800 == 0) {
        bool can = false;
        guarded([&] { can = rt.can_weave(weaver); });
        logf("stereo: LeiaSR: %lld woven pictures shown (%ux%u); the weaver %s", (long long)shown_n, woven_w, woven_h,
             can ? "can weave" : "says it cannot weave now");
    }
    *w = woven_w, *h = woven_h;
    return woven;
}

const char* leia_status() { return status.c_str(); }

void leia_shutdown() {
    drop_weaver();
    if (context && rt.destroy) guarded([] { rt.destroy(context); });
    context = nullptr;
    state = kIdle;
}

#endif  // _WIN32

}  // namespace kirby_stereo
}  // namespace mkwvk
