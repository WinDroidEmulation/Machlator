// Part of Machlator's libmlr_fsr4lite.so. From Winlator-NeuralScale v6 (https://github.com/michaelisomer-cyber/Winlator-NeuralScale,
// commit 6d102e3386093368311ae5a1592a44b04d535591, app/src/main/cpp/fsr4npu/fsr4_seam_proto.h), GPL-3.0 (LICENSE in this folder).
// Changed for Machlator on 2026-12-19: the mailbox between Windows libraries and a Vulkan layer is left out, the frame description stays.
//
// Shared in-process zero-copy Wine <-> Android Vulkan Layer mailbox/doorbell protocol
// for Winlator Ludashi FSR 4.1.1 on Qualcomm Hexagon HTP v81 NPU.
//
// Used identically by:
//   - Android ARM64 Vulkan Layer: libVkLayer_winlator_fsr4_npu.so
//   - Windows x86_64 Bridge DLLs: amd_fidelityfx_vk.dll, amd_fidelityfx_dx12.dll, nvngx.dll
#pragma once

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// Frame flags
#define WLFSR4_FLAG_RESET           (1u << 0)
#define WLFSR4_FLAG_HDR             (1u << 1)
#define WLFSR4_FLAG_SRGB_OUT        (1u << 2)
#define WLFSR4_FLAG_DEPTH_INVERTED  (1u << 3)
#define WLFSR4_FLAG_DISPLAY_RES_MV  (1u << 4)
#define WLFSR4_FLAG_SHARPEN         (1u << 5)
#define WLFSR4_FLAG_MV_JITTERED     (1u << 6)
#define WLFSR4_FLAG_AUTO_EXPOSURE   (1u << 7)
#define WLFSR4_FLAG_XESS_FALLBACK   (1u << 8) /* Bridge fell back from XeSS 3.0 -> request FSR 3.1 GPU */

// Source API tag (for logging & heuristics)
enum {
    WLFSR4_API_UNKNOWN    = 0,
    WLFSR4_API_FFX_VK     = 1,
    WLFSR4_API_FFX_DX12   = 2,
    WLFSR4_API_NGX_VK     = 3,
    WLFSR4_API_NGX_DX12   = 4,
    WLFSR4_API_XESS_VK    = 5,
    WLFSR4_API_XESS_DX12  = 6,
    WLFSR4_API_FSR3_VK    = 7,
    WLFSR4_API_FSR3_DX12  = 8,
    WLFSR4_API_FSR2_VK    = 9,
    WLFSR4_API_FSR2_DX12  = 10,
    WLFSR4_API_NGX_DX11   = 11,
};

// Preset hint
enum {
    WLFSR4_PRESET_AUTO       = 0,
    WLFSR4_PRESET_PERF       = 1,
    WLFSR4_PRESET_ULTRAPERF  = 2,
};

// In-game quality mode reported by DLSS / FidelityFX bridge -> Vulkan layer -> Left Sidebar
enum {
    WLFSR4_QUALITY_AUTO       = 0,
    WLFSR4_QUALITY_NATIVE_AA  = 1, /* DLAA / Native AA (1.0x) */
    WLFSR4_QUALITY_QUALITY    = 2, /* Quality (1.5x) */
    WLFSR4_QUALITY_BALANCED   = 3, /* Balanced (1.7x) */
    WLFSR4_QUALITY_PERF       = 4, /* Performance (2.0x) */
    WLFSR4_QUALITY_ULTRA_PERF = 5, /* Ultra Performance (3.0x) */
    WLFSR4_QUALITY_ULTRA_QUAL = 6, /* Ultra Quality (1.3x) */
};

typedef struct WlFsr4ImageRef {
    uint64_t vk_image;      /* non-dispatchable VkImage handle (guest == host under winevulkan) */
    uint64_t vk_view;       /* optional VkImageView handle (0 = layer creates its own view) */
    uint32_t vk_format;     /* VkFormat */
    uint32_t vk_layout;     /* VkImageLayout at dispatch entry & expected at exit */
    uint32_t width;
    uint32_t height;
    uint32_t aspect;        /* VkImageAspectFlags (0 = auto color/depth) */
    uint16_t subrect_x;     /* optional subrect origin X (pixels, e.g. RDR2 DLSS subrect) */
    uint16_t subrect_y;     /* optional subrect origin Y (pixels) */
} WlFsr4ImageRef;           /* 40 bytes */

typedef struct WlFsr4FrameDesc {
    uint64_t seq;
    uint64_t reserved_handle;
    WlFsr4ImageRef color;
    WlFsr4ImageRef depth;
    WlFsr4ImageRef motion;
    WlFsr4ImageRef output;
    uint32_t render_w;
    uint32_t render_h;
    uint32_t output_w;
    uint32_t output_h;
    float jitter_x;
    float jitter_y;
    float mv_scale_x;
    float mv_scale_y;
    float pre_exposure;
    float sharpness;
    float frame_time_ms;
    float camera_near;
    float camera_far;
    float camera_fov_y;
    uint32_t flags;
    uint32_t api_source;
    uint32_t preset_hint;
    uint32_t quality_mode;  /* WLFSR4_QUALITY_* */
    uint32_t pad[2];
    WlFsr4ImageRef reactive; /* optional reactive / DLSS BiasCurrentColorMask */
    WlFsr4ImageRef exposure; /* optional 1x1 ExposureTexture */
} WlFsr4FrameDesc;          /* 336 bytes */

#ifdef __cplusplus
}
#endif
