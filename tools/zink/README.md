# Mesa Zink for Android

OpenGL games (CGL / NSOpenGL, `runtime/graphics/gl`) need a desktop OpenGL. Android has none, so the APK can carry
Mesa's Zink: OpenGL over the Vulkan driver the runtime loaded (the player's choice, Turnip included).

- `build_zink.sh <mesa-X.Y.Z.tar.xz> [ndk]` builds it in Linux / WSL and puts the stripped libraries in `work/zink/`;
  `tools/build_apk.py` packs them when they are there. Used: Mesa 26.3.2 (signed by its release manager), NDK r27c.
- `patch_zink.py`: Zink takes `vkGetInstanceProcAddr` / `vkGetDeviceProcAddr` from `MLR_ZINK_VK_GIPA` /
  `MLR_ZINK_VK_GDPA` (hex addresses, set by `gl_entry.cpp` before `eglInitialize`) instead of the system's
  `libvulkan.so`.
- `native_handle.h`: the one AOSP type Mesa's Vulkan headers name on Android (not in the NDK).

The libraries are `libEGL_mesa.so` (not `libEGL.so`, which is the system's) and `libgallium-<version>.so`. Frames go to
the screen as dma-buf images, so the driver must offer `VK_KHR_external_memory_fd`, `VK_EXT_external_memory_dma_buf`
and `VK_EXT_image_drm_format_modifier` (the log line "dma-buf export (OpenGL frames)" says).

What is compiled in is MIT (Mesa, libdrm) and BSL-1.0 (`src/c11/impl/threads_posix.c`); the GPL text in Bison's
generated parsers comes with Bison's exception. Checked for 26.3.2 by the SPDX tags of every compiled source. The
texts go into the APK's licences as `Mesa-*.txt`.
