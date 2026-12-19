#pragma once

// Vela's FSR 4 (the fsr4vk Vulkan provider with Vela's changes, https://github.com/zrprod9-cmyk/vela) as the fifth
// implementation of the game's MetalFX temporal scaler (metal_runtime_mtlfx.inl kImplVela4).
//
// The provider is built from Vela's provider/ folder as a native aarch64 shared library, libvela_fsr4.so, next to
// libmachlator.so (no Vela or AMD code is part of this repository: the library is loaded with dlopen). It is the same
// FSR 4.1.1 INT8 provider Vela loads into Windows games through OptiScaler; here the MetalFX temporal scaler hands it
// the game's colour, depth and motion images directly. With VELA_NPU=1 Vela's implicit Vulkan layer
// (VK_LAYER_VELA_npu) runs the network on the Hexagon NPU (fsr4npud); without it the network runs on the GPU.
//
// Turned on by MLR_VELA_FSR4=1 (a Steam launch option, or the launcher's setting): the provider has to add its
// extensions and features to vkCreateDevice (prepare_device), which a choice made after the device exists cannot do.
// With it, Vela's FSR 4 takes the place of FSR 3.1 / FSR 4 for the game's MetalFX temporal scaler (a player's SGSR 2
// stays); FSR 3.1 runs whenever the provider cannot (not found, device refused, unsupported formats).
//
// Where the provider is looked for, first found: MLR_VELA_FSR4_LIB; libvela_fsr4.so next to the Machlator binary /
// library; Vela's own install (~/homebrew/plugins/upscale/assets/linux/libvela_fsr4.so, the user's real home: the
// runtime moves HOME to the Mac home). FSR4_VK_ASSET_ROOT names the provider's shader / model folder; unset, the
// first of <provider dir>/vela-fsr4-assets and <binary dir>/../share/vela-fsr4-assets that exists is used.

#include "../vulkan/vk_context.hpp"  // Machlator's Vulkan (VK_NO_PROTOTYPES + its own dispatch table)

#include <dlfcn.h>
#include <pwd.h>
#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <string>
#include <vector>

#include "../../third_party/ffx_api/upscalers/include/ffx_upscale.h"

namespace machlator::gfx::vela {

// The provider's own descriptor types (fsr4vk provider/ffx_vk_device_requirements.h, ffx_vk_provider.cpp).
constexpr ffxStructType_t kQueryVkPrepareDevice = 0x4656584450524550ull;
constexpr ffxStructType_t kQueryVkReleaseDevice = 0x4656584452454c53ull;
constexpr ffxStructType_t kBackendVk = 3u;
constexpr ffxStructType_t kVulkanApiVersion = 0x46535234564b4150ull;

struct QueryVkPrepareDevice {
    ffxQueryDescHeader header;
    VkPhysicalDevice physicalDevice;
    const VkDeviceCreateInfo* sourceCreateInfo;
    uint32_t apiVersion;
    PFN_vkGetPhysicalDeviceFeatures2 getPhysicalDeviceFeatures2;
    PFN_vkEnumerateDeviceExtensionProperties enumerateDeviceExtensionProperties;
    const VkDeviceCreateInfo* outputCreateInfo;
    void* token;
    const char* errorMessage;
};
struct QueryVkReleaseDevice {
    ffxQueryDescHeader header;
    void* token;
};
struct CreateBackendVk {
    ffxCreateContextDescHeader header;
    VkDevice device;
    VkPhysicalDevice physicalDevice;
    PFN_vkGetDeviceProcAddr getDeviceProcAddr;
};
struct VulkanApiVersion {
    ffxApiHeader header;
    uint32_t apiVersion;
};

struct Api {
    void* lib = nullptr;
    PfnFfxCreateContext create = nullptr;
    PfnFfxDestroyContext destroy = nullptr;
    PfnFfxDispatch dispatch = nullptr;
    PfnFfxQuery query = nullptr;
    std::string error;
    std::string path;  // the provider that was loaded
};

inline bool wanted() {
    const char* e = std::getenv("MLR_VELA_FSR4");
    return e && e[0] == '1';
}

// Directory of the binary or library this code lives in.
inline std::string own_dir() {
    Dl_info info{};
    if (!dladdr(reinterpret_cast<const void*>(&own_dir), &info) || !info.dli_fname) return {};
    std::string p = info.dli_fname;
    const size_t slash = p.rfind('/');
    return slash == std::string::npos ? std::string(".") : p.substr(0, slash);
}

// The user's own home (the passwd entry): HOME is the game's Mac home while the runtime runs.
inline std::string real_home() {
    if (const passwd* pw = getpwuid(getuid()); pw && pw->pw_dir) return pw->pw_dir;
    return {};
}

inline bool is_dir(const std::string& p) {
    struct stat st{};
    return !p.empty() && stat(p.c_str(), &st) == 0 && S_ISDIR(st.st_mode);
}

// The provider, loaded once (nullptr fields and error set when it is not there).
inline Api& api() {
    static Api a;
    static std::once_flag once;
    std::call_once(once, [] {
        const std::string dir = own_dir();
        std::vector<std::string> paths;
        if (const char* o = std::getenv("MLR_VELA_FSR4_LIB"); o && *o) paths.push_back(o);
        paths.push_back(dir + "/libvela_fsr4.so");
        if (const std::string home = real_home(); !home.empty())
            paths.push_back(home + "/homebrew/plugins/upscale/assets/linux/libvela_fsr4.so");
        std::string tried;
        for (const std::string& path : paths) {
            if (access(path.c_str(), R_OK) != 0) {
                tried += (tried.empty() ? "" : ", ") + path;
                continue;
            }
            if (!std::getenv("FSR4_VK_ASSET_ROOT")) {
                const std::string lib_dir = path.substr(0, path.rfind('/'));
                for (const std::string& assets : {lib_dir + "/vela-fsr4-assets", dir + "/../share/vela-fsr4-assets"}) {
                    if (is_dir(assets)) {
                        setenv("FSR4_VK_ASSET_ROOT", assets.c_str(), 0);
                        break;
                    }
                }
            }
            a.lib = dlopen(path.c_str(), RTLD_NOW | RTLD_LOCAL);
            if (!a.lib) {
                const char* why = dlerror();
                a.error = path + ": " + (why ? why : "dlopen failed");
                return;
            }
            a.path = path;
            break;
        }
        if (!a.lib) {
            if (a.error.empty()) a.error = "libvela_fsr4.so not found (" + tried + ")";
            return;
        }
        a.create = reinterpret_cast<PfnFfxCreateContext>(dlsym(a.lib, "ffxCreateContext"));
        a.destroy = reinterpret_cast<PfnFfxDestroyContext>(dlsym(a.lib, "ffxDestroyContext"));
        a.dispatch = reinterpret_cast<PfnFfxDispatch>(dlsym(a.lib, "ffxDispatch"));
        a.query = reinterpret_cast<PfnFfxQuery>(dlsym(a.lib, "ffxQuery"));
        if (!a.create || !a.destroy || !a.dispatch || !a.query) {
            a.error = a.path + ": an ffx entry point is missing";
            a.create = nullptr;
        }
    });
    return a;
}

inline bool available() { return wanted() && api().create != nullptr; }

// Device creation: the provider adds what it needs to `in` (extensions, features); returns the create info to pass
// to vkCreateDevice (`in` itself when the provider is off or refused). release_device() after vkCreateDevice.
struct DevicePrep;
inline DevicePrep& device_prep_storage();
struct DevicePrep {
    void* token = nullptr;
    std::string note;  // for the log
    // Structures of the caller's chain the provider does not know (it refuses any unknown sType): taken out for the
    // negotiation and put back at the end of the provider's chain, so the device keeps every feature it had.
    std::vector<VkBaseOutStructure*> set_aside;
    const VkDeviceCreateInfo* source = nullptr;
};

inline DevicePrep& device_prep_storage() {
    static DevicePrep p;
    return p;
}

// The sType of "unhandled device pNext sType=<n>" in the provider's refusal (0: another reason).
inline uint32_t refused_stype(const char* msg) {
    if (!msg) return 0;
    const char* k = std::strstr(msg, "unhandled device pNext sType=");
    return k ? static_cast<uint32_t>(std::strtoul(k + std::strlen("unhandled device pNext sType="), nullptr, 10)) : 0u;
}
inline VkBaseOutStructure* unlink_stype(const VkDeviceCreateInfo* ci, uint32_t stype) {
    auto* prev = reinterpret_cast<VkBaseOutStructure*>(const_cast<VkDeviceCreateInfo*>(ci));
    for (auto* n = prev->pNext; n; prev = n, n = n->pNext) {
        if (static_cast<uint32_t>(n->sType) == stype) {
            prev->pNext = n->pNext;
            n->pNext = nullptr;
            return n;
        }
    }
    return nullptr;
}
inline void append_chain(const VkDeviceCreateInfo* ci, const std::vector<VkBaseOutStructure*>& nodes) {
    auto* tail = reinterpret_cast<VkBaseOutStructure*>(const_cast<VkDeviceCreateInfo*>(ci));
    while (tail->pNext) tail = tail->pNext;
    for (VkBaseOutStructure* n : nodes) {
        n->pNext = nullptr;
        tail->pNext = n;
        tail = n;
    }
}
// Puts the set-aside structures back into the caller's own chain (device creation without the provider).
inline void restore_source() {
    DevicePrep& p = device_prep_storage();
    if (p.source && !p.set_aside.empty()) append_chain(p.source, p.set_aside);
    p.set_aside.clear();
}
inline DevicePrep& device_prep() { return device_prep_storage(); }
inline const VkDeviceCreateInfo* prepare_device(VkInstance instance, VkPhysicalDevice pd,
                                                const VkDeviceCreateInfo* in, uint32_t api_version) {
    DevicePrep& p = device_prep();
    if (!wanted()) return in;
    Api& a = api();
    if (!a.create) {
        p.note = "Vela FSR 4 not loaded: " + a.error;
        return in;
    }
    QueryVkPrepareDevice q{};
    q.header.type = kQueryVkPrepareDevice;
    q.physicalDevice = pd;
    q.sourceCreateInfo = in;
    q.apiVersion = api_version;
    q.getPhysicalDeviceFeatures2 = reinterpret_cast<PFN_vkGetPhysicalDeviceFeatures2>(
        vkGetInstanceProcAddr(instance, "vkGetPhysicalDeviceFeatures2"));
    q.enumerateDeviceExtensionProperties = reinterpret_cast<PFN_vkEnumerateDeviceExtensionProperties>(
        vkGetInstanceProcAddr(instance, "vkEnumerateDeviceExtensionProperties"));
    p.source = in;
    std::string aside;
    ffxReturnCode_t rc = FFX_API_RETURN_ERROR;
    for (int attempt = 0; attempt < 32; ++attempt) {
        q.outputCreateInfo = nullptr;
        q.token = nullptr;
        q.errorMessage = nullptr;
        rc = a.query(nullptr, &q.header);
        if (rc == FFX_API_RETURN_OK && q.outputCreateInfo) break;
        const uint32_t st = refused_stype(q.errorMessage);
        VkBaseOutStructure* n = st ? unlink_stype(in, st) : nullptr;
        if (!n) break;
        p.set_aside.push_back(n);
        aside += (aside.empty() ? "" : ",") + std::to_string(st);
    }
    if (rc != FFX_API_RETURN_OK || !q.outputCreateInfo) {
        p.note = std::string("Vela FSR 4: the provider refused this device (") +
                 (q.errorMessage ? q.errorMessage : "no reason") + "): FSR 3.1 instead";
        restore_source();
        return in;
    }
    p.token = q.token;
    if (!p.set_aside.empty()) append_chain(q.outputCreateInfo, p.set_aside);
    p.note = "Vela FSR 4: device prepared by the provider " + a.path + " (" + std::to_string(q.outputCreateInfo->enabledExtensionCount) +
             " extensions" + (aside.empty() ? std::string() : "; structures it does not know kept as they are: " + aside) +
             ")";
    return q.outputCreateInfo;
}
inline void release_device() {
    DevicePrep& p = device_prep();
    if (!p.token) return;
    QueryVkReleaseDevice q{};
    q.header.type = kQueryVkReleaseDevice;
    q.token = p.token;
    api().query(nullptr, &q.header);
    p.token = nullptr;
}
// The device was created with the provider's create info (prepare_device succeeded).
inline bool& device_ready() {
    static bool ready = false;
    return ready;
}

// --- the upscaler context --------------------------------------------------------------------------------------
struct Image {
    VkImage image = VK_NULL_HANDLE;
    VkFormat format = VK_FORMAT_UNDEFINED;
    uint32_t width = 0, height = 0;
};
struct Frame {
    Image color, depth, motion, output;  // output: R16G16B16A16_SFLOAT in GENERAL; inputs in SHADER_READ_ONLY_OPTIMAL
    uint32_t render_w = 0, render_h = 0, out_w = 0, out_h = 0;
    float jitter_x = 0, jitter_y = 0, mv_scale_x = 1, mv_scale_y = 1;
    float pre_exposure = 1, frame_ms = 16.6f;
    bool reset = false, depth_inverted = false;
};

struct Context {
    std::mutex mtx;
    ffxContext ctx = nullptr;
    uint32_t max_rw = 0, max_rh = 0, max_ow = 0, max_oh = 0;
    bool depth_inverted = false;
    bool failed = false;  // creation failed for these sizes: not retried until they change
    std::string error;
    std::vector<ffxContext> retired;
};
inline Context& context() {
    static Context c;
    return c;
}

inline uint32_t ffx_color_format(VkFormat f) {
    switch (f) {
        case VK_FORMAT_R16G16B16A16_SFLOAT: return FFX_API_SURFACE_FORMAT_R16G16B16A16_FLOAT;
        case VK_FORMAT_B10G11R11_UFLOAT_PACK32: return FFX_API_SURFACE_FORMAT_R11G11B10_FLOAT;
        case VK_FORMAT_E5B9G9R9_UFLOAT_PACK32: return FFX_API_SURFACE_FORMAT_R9G9B9E5_SHAREDEXP;
        default: return FFX_API_SURFACE_FORMAT_UNKNOWN;
    }
}

// Why `f` cannot go to the provider (nullptr: it can).
inline const char* unsupported(const Frame& f) {
    if (ffx_color_format(f.color.format) == FFX_API_SURFACE_FORMAT_UNKNOWN) return "colour format not R16G16B16A16 / R11G11B10 / RGB9E5";
    if (f.motion.format != VK_FORMAT_R16G16_SFLOAT) return "motion vectors not R16G16_SFLOAT";
    if (f.depth.format != VK_FORMAT_D32_SFLOAT && f.depth.format != VK_FORMAT_D32_SFLOAT_S8_UINT &&
        f.depth.format != VK_FORMAT_R32_SFLOAT)
        return "depth not D32 / D32S8 / R32";
    if (f.render_w < 64 || f.render_h < 64 || f.out_w > 3840 || f.out_h > 2160) return "size outside 64x64..3840x2160";
    if (f.render_w > f.out_w || f.render_h > f.out_h) return "input larger than output";
    return nullptr;
}

inline bool ensure_context(VkDevice dev, VkPhysicalDevice pd, uint32_t api_version, const Frame& f, std::string* why) {
    Context& c = context();
    const bool fits = c.ctx && f.render_w <= c.max_rw && f.render_h <= c.max_rh && f.out_w <= c.max_ow &&
                      f.out_h <= c.max_oh && f.depth_inverted == c.depth_inverted;
    if (fits) return true;
    Api& a = api();
    if (c.ctx) {
        // Frames recorded with it may still be on the GPU: it is set aside, not destroyed (sizes change only on a
        // resolution / mode switch, so few contexts ever pile up).
        c.retired.push_back(c.ctx);
        c.ctx = nullptr;
    }
    if (c.failed && f.render_w <= c.max_rw && f.render_h <= c.max_rh && f.out_w <= c.max_ow && f.out_h <= c.max_oh &&
        f.depth_inverted == c.depth_inverted) {
        *why = c.error;
        return false;
    }
    c.max_rw = std::max(f.render_w, f.color.width);
    c.max_rh = std::max(f.render_h, f.color.height);
    c.max_ow = f.out_w;
    c.max_oh = f.out_h;
    c.depth_inverted = f.depth_inverted;

    ffxCreateContextDescUpscale cd{};
    cd.header.type = FFX_API_CREATE_CONTEXT_DESC_TYPE_UPSCALE;
    cd.flags = FFX_UPSCALE_ENABLE_HIGH_DYNAMIC_RANGE | FFX_UPSCALE_ENABLE_AUTO_EXPOSURE |
               FFX_UPSCALE_ENABLE_DYNAMIC_RESOLUTION | (f.depth_inverted ? FFX_UPSCALE_ENABLE_DEPTH_INVERTED : 0u);
    cd.maxRenderSize = {c.max_rw, c.max_rh};
    cd.maxUpscaleSize = {c.max_ow, c.max_oh};
    CreateBackendVk be{};
    be.header.type = kBackendVk;
    be.device = dev;
    be.physicalDevice = pd;
    be.getDeviceProcAddr = vkGetDeviceProcAddr;
    VulkanApiVersion av{};
    av.header.type = kVulkanApiVersion;
    av.apiVersion = api_version;
    // Vela's NPU request (the VELANPU1 node of Vela's OptiScaler bridge): 0 off, 1 exact, 2 async (Vela's default).
    // MLR_VELA_NPU_MODE overrides it; the provider falls back to the GPU by itself without the layer or the daemon.
    struct VelaNpuDesc {
        ffxApiHeader header;
        uint32_t mode;
    } npu{};
    npu.header.type = 0x56454C414E505531ull;  // "VELANPU1"
    npu.mode = 2;
    if (const char* m = std::getenv("MLR_VELA_NPU_MODE"); m && *m >= '0' && *m <= '2') npu.mode = static_cast<uint32_t>(*m - '0');
    cd.header.pNext = &be.header;
    be.header.pNext = &av.header;
    av.header.pNext = &npu.header;
    const ffxReturnCode_t rc = a.create(&c.ctx, &cd.header, nullptr);
    if (rc != FFX_API_RETURN_OK || !c.ctx) {
        c.ctx = nullptr;
        c.failed = true;
        c.error = "ffxCreateContext returned " + std::to_string(rc) + " (FSR4_VK_LOG=1 for the provider's reason)";
        *why = c.error;
        return false;
    }
    c.failed = false;
    return true;
}

inline FfxApiResource resource(const Image& im, uint32_t ffx_format, uint32_t state, uint32_t usage) {
    FfxApiResource r{};
    r.resource = reinterpret_cast<void*>(im.image);
    r.description.type = FFX_API_RESOURCE_TYPE_TEXTURE2D;
    r.description.format = ffx_format;
    r.description.width = im.width;
    r.description.height = im.height;
    r.description.depth = 1;
    r.description.mipCount = 1;
    r.description.flags = 0;
    r.description.usage = usage;
    r.state = state;
    return r;
}

// Records FSR 4 into `cmd` (the inputs in SHADER_READ_ONLY_OPTIMAL, the output in GENERAL, earlier writes made
// visible to compute). False and *why when it cannot (nothing recorded).
inline bool record(VkDevice dev, VkPhysicalDevice pd, uint32_t api_version, VkCommandBuffer cmd, const Frame& f,
                   std::string* why) {
    if (!device_ready()) {
        *why = device_prep().note.empty() ? "the device was not prepared for Vela FSR 4 (MLR_VELA_FSR4=1 at launch)"
                                          : device_prep().note;
        return false;
    }
    if (const char* u = unsupported(f)) {
        *why = u;
        return false;
    }
    Context& c = context();
    std::lock_guard<std::mutex> lk(c.mtx);
    if (!ensure_context(dev, pd, api_version, f, why)) return false;

    ffxDispatchDescUpscale d{};
    d.header.type = FFX_API_DISPATCH_DESC_TYPE_UPSCALE;
    d.commandList = cmd;
    d.color = resource(f.color, ffx_color_format(f.color.format), FFX_API_RESOURCE_STATE_COMPUTE_READ, 0);
    const uint32_t depth_usage = f.depth.format == VK_FORMAT_D32_SFLOAT ? FFX_API_RESOURCE_USAGE_DEPTHTARGET
                                 : f.depth.format == VK_FORMAT_D32_SFLOAT_S8_UINT
                                     ? (FFX_API_RESOURCE_USAGE_DEPTHTARGET | FFX_API_RESOURCE_USAGE_STENCILTARGET)
                                     : 0u;
    d.depth = resource(f.depth, FFX_API_SURFACE_FORMAT_R32_FLOAT, FFX_API_RESOURCE_STATE_COMPUTE_READ, depth_usage);
    d.motionVectors = resource(f.motion, FFX_API_SURFACE_FORMAT_R16G16_FLOAT, FFX_API_RESOURCE_STATE_COMPUTE_READ, 0);
    d.output = resource(f.output, ffx_color_format(f.output.format) != FFX_API_SURFACE_FORMAT_UNKNOWN
                                      ? ffx_color_format(f.output.format) : FFX_API_SURFACE_FORMAT_R16G16B16A16_FLOAT,
                        FFX_API_RESOURCE_STATE_UNORDERED_ACCESS,
                        FFX_API_RESOURCE_USAGE_UAV);
    d.jitterOffset = {f.jitter_x, f.jitter_y};
    d.motionVectorScale = {f.mv_scale_x, f.mv_scale_y};
    d.renderSize = {f.render_w, f.render_h};
    d.upscaleSize = {f.out_w, f.out_h};
    d.enableSharpening = false;
    d.sharpness = 0.0f;
    d.frameTimeDelta = f.frame_ms;
    d.preExposure = f.pre_exposure > 0.0f ? f.pre_exposure : 1.0f;
    d.reset = f.reset;
    d.cameraNear = 0.1f;  // as Machlator's FSR 3.1 (kNear / kFar); the depth direction is the context's flag
    d.cameraFar = 1000.0f;
    d.cameraFovAngleVertical = 1.0f;
    d.viewSpaceToMetersFactor = 1.0f;
    d.flags = 0;
    const ffxReturnCode_t rc = api().dispatch(&c.ctx, &d.header);
    if (rc != FFX_API_RETURN_OK) {
        *why = "ffxDispatch returned " + std::to_string(rc) + " (FSR4_VK_LOG=1 for the provider's reason)";
        return false;
    }
    return true;
}

}  // namespace machlator::gfx::vela

