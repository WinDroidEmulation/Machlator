"""Machlator's patches to Mesa for Zink on Android. Usage: python3 patch_zink.py <mesa source dir>

1. src/gallium/drivers/zink/zink_screen.c: Zink takes the Vulkan entry points from the driver the runtime loaded. The
   runtime sets MLR_ZINK_VK_GIPA / MLR_ZINK_VK_GDPA to the addresses (hex) of that driver's vkGetInstanceProcAddr and
   vkGetDeviceProcAddr before eglInitialize; without them Zink loads the system's libvulkan.so as before.
2. src/egl/drivers/dri2/platform_surfaceless.c: EGL's surfaceless platform loads Zink only for a DRM render node, which
   an Android app has none of (0.4.81: "DRI2: failed to create screen"). With MESA_LOADER_DRIVER_OVERRIDE=zink it now
   falls back to Zink without DRM, as it does for swrast with LIBGL_ALWAYS_SOFTWARE (which would make Zink pick a CPU
   Vulkan device).
3. src/egl/main/eglcurrent.h: Mesa built for Android leaves desktop OpenGL out of EGL (no EGL_OPENGL_BIT config,
   eglBindAPI(EGL_OPENGL_API) refused; 0.4.82: "no desktop GL config"). Mac games use desktop OpenGL, so it is let in.
"""
import sys
from pathlib import Path

root = Path(sys.argv[1])


def patch(rel: str, marker: str, old: str, new: str, extra=None) -> None:
    path = root / rel
    src = path.read_text()
    if marker in src:
        print(f"{rel}: already patched")
        return
    if src.count(old) != 1:
        sys.exit(f"{rel}: pattern not found once")
    src = src.replace(old, new)
    if extra:
        src = extra(src)
    path.write_text(src)
    print(f"{rel}: patched")


patch("src/gallium/drivers/zink/zink_screen.c", "MLR_ZINK_VK_GIPA",
      """   screen->loader_lib = util_dl_open(VK_LIBNAME);
   if (!screen->loader_lib) {
      if (!screen->driver_name_is_inferred)
         mesa_loge("ZINK: failed to load "VK_LIBNAME);
      goto fail;
   }

   screen->vk_GetInstanceProcAddr = (PFN_vkGetInstanceProcAddr)util_dl_get_proc_address(screen->loader_lib, "vkGetInstanceProcAddr");
   screen->vk_GetDeviceProcAddr = (PFN_vkGetDeviceProcAddr)util_dl_get_proc_address(screen->loader_lib, "vkGetDeviceProcAddr");
""",
      """   /* Machlator: the Vulkan driver the runtime loaded (MLR_ZINK_VK_GIPA / MLR_ZINK_VK_GDPA, hex addresses). */
   const char *mlr_gipa = getenv("MLR_ZINK_VK_GIPA");
   const char *mlr_gdpa = getenv("MLR_ZINK_VK_GDPA");
   if (mlr_gipa && *mlr_gipa && mlr_gdpa && *mlr_gdpa) {
      screen->loader_lib = NULL;
      screen->vk_GetInstanceProcAddr = (PFN_vkGetInstanceProcAddr)(uintptr_t)strtoull(mlr_gipa, NULL, 16);
      screen->vk_GetDeviceProcAddr = (PFN_vkGetDeviceProcAddr)(uintptr_t)strtoull(mlr_gdpa, NULL, 16);
   } else {
   screen->loader_lib = util_dl_open(VK_LIBNAME);
   if (!screen->loader_lib) {
      if (!screen->driver_name_is_inferred)
         mesa_loge("ZINK: failed to load "VK_LIBNAME);
      goto fail;
   }

   screen->vk_GetInstanceProcAddr = (PFN_vkGetInstanceProcAddr)util_dl_get_proc_address(screen->loader_lib, "vkGetInstanceProcAddr");
   screen->vk_GetDeviceProcAddr = (PFN_vkGetDeviceProcAddr)util_dl_get_proc_address(screen->loader_lib, "vkGetDeviceProcAddr");
   }
""",
      lambda s: s if "#include <stdlib.h>" in s else s.replace('#include "zink_screen.h"',
                                                              '#include "zink_screen.h"\n#include <stdlib.h>', 1))

patch("src/egl/drivers/dri2/platform_surfaceless.c", "Machlator:",
      """   if (!driver_loaded && disp->Options.ForceSoftware) {
      _eglLog(_EGL_DEBUG, "Falling back to surfaceless swrast without DRM.");""",
      """   /* Machlator: Zink without a DRM device (Android apps have no render node). */
   if (!driver_loaded && (disp->Options.ForceSoftware || disp->Options.Zink)) {
      _eglLog(_EGL_DEBUG, "Falling back to surfaceless swrast / zink without DRM.");""")

patch("src/egl/main/eglcurrent.h", "Machlator:",
      """#if HAVE_OPENGL && !DETECT_OS_ANDROID
   /* OpenGL is not a valid/supported API on Android */""",
      """#if HAVE_OPENGL /* Machlator: desktop OpenGL on Android too (Mac games through Zink) */""")
