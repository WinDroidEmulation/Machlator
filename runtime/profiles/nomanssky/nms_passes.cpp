// No Man's Sky (Hello Games, the Mac build): what its renderer may be spared.
//
// Every frame the game draws the whole surroundings (terrain, sky; pipelineimagebasedlightingrender) into mip 0 of a
// 512x256 R11G11B10Float map, two hemispheres side by side, and makes its mips: the light and the reflections of the
// scene come from it. Its terrain shader (terrain_frag_refl_dualp_ggx, 100 texture reads) is the largest the game has: on
// an Adreno 825 the pass took 9.0 of the frame's 26 ms (2026-12-19, log 214745), a third, more than the G-buffer. The
// game's own pipeline files give handhelds a 128x64 map; the Mac gets the desktop's size.
//
// The map changes little from frame to frame, so it is drawn one hemisphere per frame: each is at most one frame older
// than the game's.

#include <atomic>

#include "../../game/engine_module.hpp"
#include "../../game/game_runner.hpp"
#include "../../graphics/metal/metal_api.hpp"
#include "../../loader/dyld_compat.hpp"

namespace machlator::profiles::nomanssky {
namespace {

constexpr const char* kBundle = "uk.co.hellogames.nms";

void on_image(loader::LoadedImage& img, const game::RunnerConfig& cfg) {
    static std::atomic<bool> s_done{false};
    if (!img.parsed.has_main || cfg.bundle_id != kBundle || s_done.exchange(true)) return;
    gfx::metal::SplitPass map;
    map.width = 512;
    map.height = 256;
    map.color_format = 92;  // MTLPixelFormatRG11B10Float
    map.mips = 10;
    gfx::metal::set_split_pass(map);
}

game::ImageHookRegistration g_registration(&on_image);

}  // namespace
}  // namespace machlator::profiles::nomanssky
