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
//
// And its texture streaming (build with LC_UUID 7b7b4032..., read 2026-12-20 after log 104716):
//
//   The budget. cTkTexture::InitMipStats takes it from engine setting 0x30: by the texture quality 512 MiB (low, medium),
//   1024 (high) or 2048 (ultra), and by recommendedMaxWorkingSetSize 512 more above 4.4 GiB, 1024 above 6.3, 1536 above
//   10.3. The smallest Mac (8 GB) answers 5.3 GiB, so no Mac gets less than 1024 MiB; our 3 GiB at most (1.5 with "4 GB" in
//   the launcher) left 512. Once it is used up, CommitMemoryDownToMip makes no texture, its caller does not look, and the
//   first upload into it ends the game (SIGSEGV at 0x102ffef5c) in a crash handler that waits for ever: a frozen picture.
//   So the game is told what that Mac says. It does nothing else with the number.
//
//   The waits. CommitMemoryDownToMip and DecommitMemoryUpToMip copy the levels into a new texture and wait for the GPU on
//   the main thread, then only put the old texture on their list of things to destroy (copy_wait.hpp).
//
//   The baking (logs 112053, 112538). cGcProceduralTextureManager::BakeTexture paints each ship's, creature's and
//   building's texture on an RGBA8 canvas (cGcRendertargetTextureCache, flags 0x41000114: all levels) and has every level
//   compressed on the GPU, as many textures in one frame as have their sources ready: command buffers of 1.0-1.6 s while a
//   world loads. Under the texture size limit most of that is for levels the textures go without (bake_skip.hpp). The
//   terrain uses a second cache (flags 0x102: one level), which keeps its size.

#include <atomic>

#include "../../game/engine_module.hpp"
#include "../../game/game_runner.hpp"
#include "../../graphics/metal/metal_api.hpp"
#include "../../loader/dyld_compat.hpp"

namespace machlator::profiles::nomanssky {
namespace {

constexpr const char* kBundle = "uk.co.hellogames.nms";
constexpr uint64_t kSmallestMacWorkingSet = (8ull << 30) / 3 * 2;  // a Mac with 8 GB: two thirds of it

void on_image(loader::LoadedImage& img, const game::RunnerConfig& cfg) {
    static std::atomic<bool> s_done{false};
    if (!img.parsed.has_main || cfg.bundle_id != kBundle || s_done.exchange(true)) return;
    gfx::metal::SplitPass map;
    map.width = 512;
    map.height = 256;
    map.color_format = 92;  // MTLPixelFormatRG11B10Float
    map.mips = 10;
    gfx::metal::set_split_pass(map);
    gfx::metal::set_working_set_answer(kSmallestMacWorkingSet);
    gfx::metal::skip_texture_copy_waits();
    gfx::metal::spare_left_out_bakes();
}

game::ImageHookRegistration g_registration(&on_image);

}  // namespace
}  // namespace machlator::profiles::nomanssky
