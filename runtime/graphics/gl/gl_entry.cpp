// The host's EGL, and the gl* functions a game imports or looks up: bound to the host GL's own entry points, so no
// runtime code runs per call, except for the few functions whose Apple and Linux calling conventions differ (thunks,
// tools/gen_gl_entries.py).

#include <dlfcn.h>

#include <algorithm>
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <memory>
#include <mutex>
#include <string>
#include <string_view>
#include <vector>

#include "../../core/logger.hpp"
#ifdef __ANDROID__
#include <cstdlib>

#include "../vulkan/vk_context.hpp"
#endif
#include "gl_api.hpp"
#include "gl_host.hpp"
#include "gl_shader_source.hpp"

namespace machlator::gfx::gl {
namespace {

constexpr const char* kTag = "MLR_GL";

enum class GlBind : uint8_t {
    kDirect,  // the host's entry point itself
    kThunk,   // kGlThunks[index], calling the host's entry point in g_gl_thunk_targets[index]
    kNone,    // not bound: an APPLE / ATI extension or a name gl.xml does not have
};
struct GlEntry {
    const char* name;
    GlBind bind;
    int index;
};

}  // namespace
}  // namespace machlator::gfx::gl

// The host entry points behind the thunks, by thunk index: C linkage, the stack-layout thunks load them by name.
// Hidden: the thunks address it PC-relative, which a shared library (Android's) links only for a local symbol.
extern "C" __attribute__((visibility("hidden"))) void* g_gl_thunk_targets[];

namespace machlator::gfx::gl {
#include "gl_entries.inc"
}  // namespace machlator::gfx::gl

extern "C" {
void* g_gl_thunk_targets[machlator::gfx::gl::kGlThunkCount] = {};

// GLhandleARB is a pointer on macOS, a 32-bit integer on Linux: the handles come back as 32-bit values and are widened
// into the game's array. The thunk index is looked up by name (gl_entries.inc lists it among the GLhandleARB thunks).
uint64_t mlr_gl_glGetAttachedObjectsARB_impl(void* target, uint32_t container, int32_t max_count, int32_t* count,
                                             void** objects) {
    const int32_t n = max_count > 0 ? max_count : 0;
    std::vector<uint32_t> handles(static_cast<size_t>(n));
    int32_t got = 0;
    reinterpret_cast<void (*)(uint32_t, int32_t, int32_t*, uint32_t*)>(target)(container, n, &got, handles.data());
    got = std::clamp(got, 0, n);
    for (int32_t i = 0; objects && i < got; ++i) objects[i] = reinterpret_cast<void*>(uintptr_t{handles[i]});
    if (count) *count = got;
    return 0;
}
}

namespace machlator::gfx::gl {
namespace {

void* thunk_target(const char* name);
void* gl_proc(const char* name);

}  // namespace
}  // namespace machlator::gfx::gl

extern "C" void mlr_gl_glGetAttachedObjectsARB(uint32_t container, int32_t max_count, int32_t* count, void** objects) {
    static void* const target = machlator::gfx::gl::thunk_target("glGetAttachedObjectsARB");
    mlr_gl_glGetAttachedObjectsARB_impl(target, container, max_count, count, objects);
}

namespace machlator::gfx::gl {
namespace {

std::once_flag g_egl_once;
Egl g_egl;
bool g_egl_ok = false;

// The host's libEGL, opened once for the imports and the contexts. Android has no desktop GL of its own: there it is
// the APK's Mesa build (Zink, OpenGL over Vulkan), named apart from the system's libEGL.so. Without it the game has no
// OpenGL, logged here once.
#ifdef __ANDROID__
constexpr const char* kEglLibrary = "libEGL_mesa.so";
#else
constexpr const char* kEglLibrary = "libEGL.so.1";
#endif

void* egl_library() {
    static void* const lib = [] {
        void* l = dlopen(kEglLibrary, RTLD_NOW | RTLD_LOCAL);
        if (!l) MLR_LOGE(kTag, "EGL: %s not loaded (%s): no OpenGL", kEglLibrary, dlerror());
        return l;
    }();
    return lib;
}

#ifdef __ANDROID__
// Zink draws through the Vulkan driver the runtime loaded (the player's choice, e.g. Turnip), not the system's
// libvulkan.so: Machlator's patch to zink_screen.c reads these two addresses at eglInitialize.
void hand_vulkan_to_zink() {
    // EGL's surfaceless platform takes Zink without a DRM device (an app has none) only when asked for it by name
    // (github.com/K1rAQu/Machlator-Zink, patches/).
    setenv("MESA_LOADER_DRIVER_OVERRIDE", "zink", 1);
    char gipa[32], gdpa[32];
    if (!vkGetInstanceProcAddr || !vkGetDeviceProcAddr) {
        MLR_LOGW(kTag, "Zink: the runtime's Vulkan is not loaded yet: Zink takes the system's driver");
        return;
    }
    std::snprintf(gipa, sizeof(gipa), "%llx",
                  static_cast<unsigned long long>(reinterpret_cast<uintptr_t>(vkGetInstanceProcAddr)));
    std::snprintf(gdpa, sizeof(gdpa), "%llx",
                  static_cast<unsigned long long>(reinterpret_cast<uintptr_t>(vkGetDeviceProcAddr)));
    setenv("MLR_ZINK_VK_GIPA", gipa, 1);
    setenv("MLR_ZINK_VK_GDPA", gdpa, 1);
    MLR_LOGI(kTag, "Zink: draws through the runtime's Vulkan driver");
}
#endif

bool has_ext(const char* list, const char* name) {
    if (!list) return false;
    const size_t n = std::strlen(name);
    for (const char* p = list; (p = std::strstr(p, name)) != nullptr; p += n) {
        if ((p == list || p[-1] == ' ') && (p[n] == ' ' || p[n] == '\0')) return true;
    }
    return false;
}

template <typename F>
bool load(void* lib, F& out, const char* name) {
    out = reinterpret_cast<F>(dlsym(lib, name));
    return out != nullptr;
}

template <typename F>
bool load_gl(F& out, const char* name) {
    out = reinterpret_cast<F>(g_egl.GetProcAddress(name));
    return out != nullptr;
}

void init_egl() {
    void* lib = egl_library();
    if (!lib) return;
    Egl& e = g_egl;
    bool ok = load(lib, e.GetProcAddress, "eglGetProcAddress") && load(lib, e.GetError, "eglGetError") &&
              load(lib, e.Initialize, "eglInitialize") && load(lib, e.QueryString, "eglQueryString") &&
              load(lib, e.BindAPI, "eglBindAPI") && load(lib, e.ChooseConfig, "eglChooseConfig") &&
              load(lib, e.GetConfigAttrib, "eglGetConfigAttrib") &&
              load(lib, e.CreateContext, "eglCreateContext") && load(lib, e.DestroyContext, "eglDestroyContext") &&
              load(lib, e.CreatePbufferSurface, "eglCreatePbufferSurface") &&
              load(lib, e.DestroySurface, "eglDestroySurface") && load(lib, e.MakeCurrent, "eglMakeCurrent") &&
              load(lib, e.ReleaseThread, "eglReleaseThread") && load(lib, e.GetPlatformDisplay, "eglGetPlatformDisplay") &&
              load(lib, e.CreateImage, "eglCreateImage") && load(lib, e.DestroyImage, "eglDestroyImage");
    if (!ok) {
        MLR_LOGE(kTag, "EGL: %s lacks an EGL 1.5 function: no OpenGL", kEglLibrary);
        return;
    }
#ifdef __ANDROID__
    hand_vulkan_to_zink();
#endif
    e.dpy = e.GetPlatformDisplay(EGL_PLATFORM_SURFACELESS_MESA, nullptr, nullptr);
    EGLint major = 0, minor = 0;
    if (!e.dpy || !e.Initialize(e.dpy, &major, &minor)) {
        MLR_LOGE(kTag, "EGL: no surfaceless display (EGL error 0x%x): no OpenGL", e.GetError());
        return;
    }
    const char* exts = e.QueryString(e.dpy, EGL_EXTENSIONS);
    e.surfaceless = has_ext(exts, "EGL_KHR_surfaceless_context");
    e.colorspace = has_ext(exts, "EGL_KHR_gl_colorspace");
    e.dma_buf = has_ext(exts, "EGL_EXT_image_dma_buf_import") && has_ext(exts, "EGL_EXT_image_dma_buf_import_modifiers");
    ok = load_gl(e.GetIntegerv, "glGetIntegerv") && load_gl(e.IsEnabled, "glIsEnabled") &&
         load_gl(e.Enable, "glEnable") && load_gl(e.Disable, "glDisable") && load_gl(e.GenTextures, "glGenTextures") &&
         load_gl(e.DeleteTextures, "glDeleteTextures") && load_gl(e.BindTexture, "glBindTexture") &&
         load_gl(e.ActiveTexture, "glActiveTexture") && load_gl(e.GenFramebuffers, "glGenFramebuffers") &&
         load_gl(e.DeleteFramebuffers, "glDeleteFramebuffers") && load_gl(e.BindFramebuffer, "glBindFramebuffer") &&
         load_gl(e.FramebufferTexture2D, "glFramebufferTexture2D") &&
         load_gl(e.CheckFramebufferStatus, "glCheckFramebufferStatus") && load_gl(e.ReadBuffer, "glReadBuffer") &&
         load_gl(e.BlitFramebuffer, "glBlitFramebuffer") &&
         load_gl(e.EGLImageTargetTexture2DOES, "glEGLImageTargetTexture2DOES") && load_gl(e.Finish, "glFinish") &&
         load_gl(e.Flush, "glFlush") && load_gl(e.GetString, "glGetString");
    e.GetStringi = reinterpret_cast<decltype(e.GetStringi)>(e.GetProcAddress("glGetStringi"));  // GL 3.0
    load_gl(e.GlGetError, "glGetError");
    load_gl(e.TexParameteri, "glTexParameteri");
    load_gl(e.CreateMemoryObjectsEXT, "glCreateMemoryObjectsEXT");
    load_gl(e.DeleteMemoryObjectsEXT, "glDeleteMemoryObjectsEXT");
    load_gl(e.MemoryObjectParameterivEXT, "glMemoryObjectParameterivEXT");
    load_gl(e.ImportMemoryFdEXT, "glImportMemoryFdEXT");
    load_gl(e.TexStorageMem2DEXT, "glTexStorageMem2DEXT");
    load_gl(e.GetIntegeri_v, "glGetIntegeri_v");
    load_gl(e.ColorMaski, "glColorMaski");
    load_gl(e.ScissorIndexed, "glScissorIndexed");
    load_gl(e.ClearBufferfv, "glClearBufferfv");
    load_gl(e.BindBuffer, "glBindBuffer");
    load_gl(e.PixelStorei, "glPixelStorei");
    load_gl(e.ReadPixels, "glReadPixels");
    load_gl(e.DrawBuffer, "glDrawBuffer");
    load_gl(e.DebugMessageCallback, "glDebugMessageCallback");
    load_gl(e.DebugMessageControl, "glDebugMessageControl");
    if (!ok) {
        MLR_LOGE(kTag, "EGL: the host GL lacks a function the runtime calls: no OpenGL");
        return;
    }
    MLR_LOGI(kTag, "EGL %d.%d (%s, %s): surfaceless contexts %s, sRGB pbuffers %s, dma-buf import %s", major, minor,
             e.QueryString(e.dpy, EGL_VENDOR), e.QueryString(e.dpy, EGL_VERSION), e.surfaceless ? "yes" : "no",
             e.colorspace ? "yes" : "no", e.dma_buf ? "yes" : "no");
    g_egl_ok = true;
}

const GlEntry* find_entry(std::string_view name) {
    const auto* end = std::end(kGlEntries);
    const auto* it = std::lower_bound(std::begin(kGlEntries), end, name,
                                      [](const GlEntry& e, std::string_view n) { return std::string_view(e.name) < n; });
    return it != end && name == it->name ? it : nullptr;
}

void* thunk_target(const char* name) {
    const GlEntry* e = find_entry(name);
    return e && e->bind == GlBind::kThunk ? g_gl_thunk_targets[e->index] : nullptr;
}

std::mutex g_resolve_mtx;

// What a Mac's OpenGL says of itself, from the host's answers: its version (2.1 for a legacy context, 4.1 for a core
// one; the host's if lower) and the host's extensions without those a Mac cannot have. A game told 4.6, or
// GL_KHR_debug, looks up functions dlsym does not give it (LOVE called a null glDebugMessageCallback).
struct MacAnswers {
    std::string version, glsl, extensions;  // GL_VERSION, GL_SHADING_LANGUAGE_VERSION, GL_EXTENSIONS
    std::vector<std::string> list;          // glGetStringi(GL_EXTENSIONS, i)
    GLint major = 0, minor = 0;
};
std::mutex g_answers_mtx;
std::unique_ptr<MacAnswers> g_answers[2];  // legacy, core

// All the extensions a Mac reports for a core context (Apple's OpenGL Capabilities Tables, the page on Core; the same
// names as in its gl3ext.h). Everything else that is in 4.1 it does not name. A game finds what it may use by these, so a
// longer list sends it into code no Mac has ever run (eON chooses a dozen of its ways by them). Sorted.
constexpr const char* kMacCoreExtensions[] = {
    "GL_APPLE_client_storage", "GL_APPLE_container_object_shareable", "GL_APPLE_flush_render",
    "GL_APPLE_object_purgeable", "GL_APPLE_rgb_422", "GL_APPLE_row_bytes", "GL_APPLE_texture_range",
    "GL_ARB_ES2_compatibility", "GL_ARB_blend_func_extended", "GL_ARB_draw_buffers_blend", "GL_ARB_draw_indirect",
    "GL_ARB_explicit_attrib_location", "GL_ARB_gpu_shader5", "GL_ARB_gpu_shader_fp64", "GL_ARB_instanced_arrays",
    "GL_ARB_internalformat_query", "GL_ARB_occlusion_query2", "GL_ARB_sample_shading", "GL_ARB_sampler_objects",
    "GL_ARB_separate_shader_objects", "GL_ARB_shader_bit_encoding", "GL_ARB_shader_subroutine",
    "GL_ARB_shading_language_include", "GL_ARB_tessellation_shader", "GL_ARB_texture_buffer_object_rgb32",
    "GL_ARB_texture_cube_map_array", "GL_ARB_texture_gather", "GL_ARB_texture_query_lod", "GL_ARB_texture_rgb10_a2ui",
    "GL_ARB_texture_storage", "GL_ARB_texture_swizzle", "GL_ARB_timer_query", "GL_ARB_transform_feedback2",
    "GL_ARB_transform_feedback3", "GL_ARB_vertex_attrib_64bit", "GL_ARB_vertex_type_2_10_10_10_rev",
    "GL_ARB_viewport_array", "GL_ATI_texture_mirror_once", "GL_EXT_debug_label", "GL_EXT_debug_marker",
    "GL_EXT_depth_bounds_test", "GL_EXT_framebuffer_multisample_blit_scaled", "GL_EXT_texture_compression_s3tc",
    "GL_EXT_texture_filter_anisotropic", "GL_EXT_texture_mirror_clamp", "GL_EXT_texture_sRGB_decode",
    "GL_NV_texture_barrier"};
static_assert(std::is_sorted(std::begin(kMacCoreExtensions), std::end(kMacCoreExtensions),
                             [](std::string_view a, std::string_view b) { return a < b; }));

bool mac_has_extension(std::string_view name, bool core_41) {
    const auto less = [](std::string_view a, std::string_view b) { return a < b; };
    if (core_41 && !std::binary_search(std::begin(kMacCoreExtensions), std::end(kMacCoreExtensions), name, less)) return false;
    return !std::binary_search(std::begin(kGlExtensionsWithoutMacFunctions), std::end(kGlExtensionsWithoutMacFunctions),
                               name, [](std::string_view a, std::string_view b) { return a < b; });
}

// For the current context; nullptr without one.
const MacAnswers* mac_answers() {
    const CurrentProfile profile = current_profile();
    const Egl* e = profile == CurrentProfile::kNone ? nullptr : egl();
    if (!e) return nullptr;
    const bool core = profile == CurrentProfile::kCore;
    std::lock_guard lock(g_answers_mtx);
    if (g_answers[core]) return g_answers[core].get();
    const char* version = reinterpret_cast<const char*>(e->GetString(GL_VERSION));
    if (!version) return nullptr;
    auto a = std::make_unique<MacAnswers>();
    int major = 0, minor = 0, used = 0;
    std::sscanf(version, "%d.%d%n", &major, &minor, &used);
    const int mac_major = core ? 4 : 2, mac_minor = 1;
    const char* glsl = reinterpret_cast<const char*>(e->GetString(GL_SHADING_LANGUAGE_VERSION));
    if (major * 10 + minor > mac_major * 10 + mac_minor) {
        a->version = std::to_string(mac_major) + "." + std::to_string(mac_minor) + (version + used);
        a->glsl = core ? "4.10" : "1.20";
        a->major = mac_major;
        a->minor = mac_minor;
    } else {
        a->version = version;
        a->glsl = glsl ? glsl : "";
        a->major = major;
        a->minor = minor;
    }
    GLint n = 0;
    e->GetIntegerv(GL_NUM_EXTENSIONS, &n);
    // A host below 4.1 says by its extensions what a Mac says by its version number: there the list stays the host's.
    const bool core_41 = core && a->major * 10 + a->minor >= 41;
    for (GLint i = 0; e->GetStringi && i < n; ++i) {
        const char* name = reinterpret_cast<const char*>(e->GetStringi(GL_EXTENSIONS, static_cast<GLuint>(i)));
        if (name && mac_has_extension(name, core_41)) a->list.emplace_back(name);
    }
    for (const std::string& name : a->list) a->extensions += (a->extensions.empty() ? "" : " ") + name;
    MLR_LOGI(kTag, "%s context: told GL %s (the host's %d.%d), %zu of %d extensions (a Mac does not have the "
             "others)", core ? "Core" : "Legacy", a->version.c_str(), major, minor, a->list.size(), n);
    g_answers[core] = std::move(a);
    return g_answers[core].get();
}

// Without a current context these answer as on macOS (nothing), and a Metal game that asks does not make EGL's display.
const uint8_t* mac_glGetString(GLenum name) {
    if (current_profile() == CurrentProfile::kNone) return nullptr;
    if (name == GL_VERSION || name == GL_SHADING_LANGUAGE_VERSION || name == GL_EXTENSIONS) {
        if (const MacAnswers* a = mac_answers()) {
            const std::string& s = name == GL_VERSION ? a->version : name == GL_EXTENSIONS ? a->extensions : a->glsl;
            // A core context has no GL_EXTENSIONS string: the host's error for it stands.
            if (name != GL_EXTENSIONS || current_profile() != CurrentProfile::kCore) {
                return reinterpret_cast<const uint8_t*>(s.c_str());
            }
        }
    }
    const Egl* e = egl();
    return e ? e->GetString(name) : nullptr;
}

const uint8_t* mac_glGetStringi(GLenum name, GLuint index) {
    if (current_profile() == CurrentProfile::kNone) return nullptr;
    const Egl* e = egl();
    if (!e || !e->GetStringi) return nullptr;
    if (name == GL_EXTENSIONS) {
        if (const MacAnswers* a = mac_answers()) {
            if (index < a->list.size()) return reinterpret_cast<const uint8_t*>(a->list[index].c_str());
            index = ~0u;  // past the game's list: the host raises GL_INVALID_VALUE
        }
    }
    return e->GetStringi(name, index);
}

// The game's GLSL, changed only where Apple's compiler takes what Mesa's refuses (gl_shader_source.hpp).
std::string mac_source(GLsizei count, const char* const* strings, const GLint* lengths) {
    std::string whole;
    for (GLsizei i = 0; i < count; ++i) {
        if (!strings[i]) return {};  // the host's error
        whole += lengths && lengths[i] >= 0 ? std::string_view(strings[i], static_cast<size_t>(lengths[i]))
                                            : std::string_view(strings[i]);
    }
    std::string changed = outputs_set_in_main(whole);
    static std::atomic<bool> s_told{false};
    if (!changed.empty() && !s_told.exchange(true)) {
        MLR_LOGI(kTag, "The game's GLSL gives outputs their values where they are declared, which only Apple's compiler "
                 "takes: they are set in main() instead (logged once)");
    }
    return changed;
}

// Also as glShaderSourceARB: its GLhandleARB is a pointer on macOS, the same register with the number in its low half.
template <bool kArb>
void mac_glShaderSource(GLuint shader, GLsizei count, const char* const* strings, const GLint* lengths) {
    static const auto host = reinterpret_cast<void (*)(GLuint, GLsizei, const char* const*, const GLint*)>(
        gl_proc(kArb ? "glShaderSourceARB" : "glShaderSource"));
    if (count == 0 && !strings) return;  // a game drops a compiled shader's text so; Mesa calls it an error
    const std::string changed = count > 0 && strings ? mac_source(count, strings, lengths) : std::string();
    if (changed.empty()) return host(shader, count, strings, lengths);
    const char* const text = changed.c_str();
    host(shader, 1, &text, nullptr);
}

GLuint mac_glCreateShaderProgramv(GLenum type, GLsizei count, const char* const* strings) {
    static const auto host =
        reinterpret_cast<GLuint (*)(GLenum, GLsizei, const char* const*)>(gl_proc("glCreateShaderProgramv"));
    const std::string changed = count > 0 && strings ? mac_source(count, strings, nullptr) : std::string();
    if (changed.empty()) return host(type, count, strings);
    const char* const text = changed.c_str();
    return host(type, 1, &text);
}

void mac_glGetIntegerv(GLenum name, GLint* data) {
    if (current_profile() == CurrentProfile::kNone) return;
    if (data && (name == GL_MAJOR_VERSION || name == GL_MINOR_VERSION || name == GL_NUM_EXTENSIONS)) {
        if (const MacAnswers* a = mac_answers()) {
            *data = name == GL_MAJOR_VERSION ? a->major : name == GL_MINOR_VERSION ? a->minor
                                                                                   : static_cast<GLint>(a->list.size());
            return;
        }
    }
    if (const Egl* e = egl()) e->GetIntegerv(name, data);
}

}  // namespace

const Egl* egl() {
    std::call_once(g_egl_once, init_egl);
    return g_egl_ok ? &g_egl : nullptr;
}

void probe_opengl() {
    const Egl* e = egl();
    if (!e) {
        MLR_LOGW(kTag, "OpenGL probe: no EGL (see above)");
        return;
    }
    const EGLint cfg_attrs[] = {EGL_RENDERABLE_TYPE, EGL_OPENGL_BIT, EGL_SURFACE_TYPE, EGL_PBUFFER_BIT, EGL_NONE};
    EGLConfig cfg = nullptr;
    EGLint n = 0;
    if (!e->ChooseConfig(e->dpy, cfg_attrs, &cfg, 1, &n) || n < 1) {
        const char* apis = e->QueryString(e->dpy, EGL_CLIENT_APIS);
        MLR_LOGW(kTag, "OpenGL probe: no desktop GL config (EGL error 0x%x; EGL's APIs: %s)", e->GetError(),
                 apis ? apis : "?");
        return;
    }
    e->BindAPI(EGL_OPENGL_API);
    const EGLint pb_attrs[] = {EGL_WIDTH, 64, EGL_HEIGHT, 64, EGL_NONE};
    EGLSurface pb = e->CreatePbufferSurface(e->dpy, cfg, pb_attrs);
    for (const bool core : {true, false}) {
        const EGLint core_attrs[] = {EGL_CONTEXT_MAJOR_VERSION, 4, EGL_CONTEXT_MINOR_VERSION, 1,
                                     EGL_CONTEXT_OPENGL_PROFILE_MASK, EGL_CONTEXT_OPENGL_CORE_PROFILE_BIT, EGL_NONE};
        const EGLint compat_attrs[] = {EGL_CONTEXT_OPENGL_PROFILE_MASK, EGL_CONTEXT_OPENGL_COMPATIBILITY_PROFILE_BIT,
                                       EGL_NONE};
        EGLContext ctx = e->CreateContext(e->dpy, cfg, nullptr, core ? core_attrs : compat_attrs);
        if (!ctx) {
            MLR_LOGW(kTag, "OpenGL probe: no %s context (EGL error 0x%x)", core ? "4.1 core" : "compatibility",
                     e->GetError());
            continue;
        }
        if (e->MakeCurrent(e->dpy, pb, pb, ctx)) {
            auto str = [&](GLenum what) {
                const uint8_t* s = e->GetString(what);
                return s ? reinterpret_cast<const char*>(s) : "?";
            };
            MLR_LOGI(kTag, "OpenGL probe (%s): %s | %s | %s | GLSL %s", core ? "4.1 core" : "compatibility",
                     str(GL_VENDOR), str(GL_RENDERER), str(GL_VERSION), str(GL_SHADING_LANGUAGE_VERSION));
            e->MakeCurrent(e->dpy, nullptr, nullptr, nullptr);
        } else {
            MLR_LOGW(kTag, "OpenGL probe: %s context not made current (EGL error 0x%x)",
                     core ? "4.1 core" : "compatibility", e->GetError());
        }
        e->DestroyContext(e->dpy, ctx);
    }
    if (pb) e->DestroySurface(e->dpy, pb);
    e->ReleaseThread();
}

namespace {
// eglGetProcAddress alone, to bind a game's gl* imports: the display is made with the first context, so a Metal game
// that links GL functions only loads libEGL.
void* gl_proc(const char* name) {
    static const auto get_proc = [] {
        void* lib = egl_library();
        return lib ? reinterpret_cast<void* (*)(const char*)>(dlsym(lib, "eglGetProcAddress")) : nullptr;
    }();
    return get_proc ? get_proc(name) : nullptr;
}
}  // namespace

void* resolve_gl_import(const std::string& lib_base, const std::string& sym) {
    if (!(lib_base.empty() || lib_base == "OpenGL" || lib_base == "libGL.dylib")) return nullptr;
    if (sym.size() < 4 || sym[0] != '_' || sym[1] != 'g' || sym[2] != 'l') return nullptr;
    const GlEntry* entry = find_entry(std::string_view(sym).substr(1));
    if (!entry) return nullptr;  // macOS does not export it
    if (entry->bind == GlBind::kNone) {
        MLR_LOGW(kTag, "%s: not implemented (%s)", entry->name, lib_base.empty() ? "dlsym" : "import");
        return nullptr;
    }
    const std::string_view name = entry->name;
    if (name == "glGetString") return reinterpret_cast<void*>(&mac_glGetString);
    if (name == "glGetStringi") return gl_proc("glGetStringi") ? reinterpret_cast<void*>(&mac_glGetStringi) : nullptr;
    if (name == "glGetIntegerv") return reinterpret_cast<void*>(&mac_glGetIntegerv);
    void* host = gl_proc(entry->name);
    if (!host) {
        if (egl_library()) MLR_LOGW(kTag, "%s: the host GL has no such function", entry->name);
        return nullptr;
    }
    if (name == "glShaderSource") return reinterpret_cast<void*>(&mac_glShaderSource<false>);
    if (name == "glShaderSourceARB") return reinterpret_cast<void*>(&mac_glShaderSource<true>);
    if (name == "glCreateShaderProgramv") return reinterpret_cast<void*>(&mac_glCreateShaderProgramv);
    if (entry->bind == GlBind::kDirect) return host;
    std::lock_guard lock(g_resolve_mtx);
    if (!g_gl_thunk_targets[entry->index]) MLR_LOGI(kTag, "%s: bound through a calling-convention thunk", entry->name);
    g_gl_thunk_targets[entry->index] = host;
    return kGlThunks[entry->index];
}

}  // namespace machlator::gfx::gl
