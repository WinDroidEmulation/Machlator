#pragma once

// Textures a game bakes on the GPU, under the texture size limit (MACHLATOR_TEXTURE_MAX).
//
// No Man's Sky paints its textures itself: it draws layers into an RGBA8 canvas of the texture's size, makes the canvas's
// levels, and for every level runs a compression shader (BC7: about 18,000 instructions a block) into an integer target,
// copies that into a buffer and the buffer into the texture. Nothing spreads this over frames: while a world loads it bakes
// 15 sets of 2048x4096 textures in one frame, 470 ms of GPU time, and single command buffers of 1.0-1.6 s (2026-12-19 log
// 214745, 2026-12-20 logs 112053 and 112538). Those are the freezes. With the limit at 512 two thirds of it compressed
// levels the texture does not have, out of a canvas 64 times too large.
//
// So for a game whose profile asks for it (spare_left_out_bakes, metal_api.hpp):
//   - the canvas is made without the levels the texture goes without (bake_canvas_shape + texture_mip_skip), and passes into
//     its first level are drawn at the size it has (RtShrink);
//   - a compression draw is recorded with its vertex count in memory (an indirect draw). Only when the game copies the
//     result into the texture is it known that the level is left out; the count then becomes 0, before the command buffer
//     is submitted (ScratchDraws). Nothing is guessed: a result that goes anywhere else is drawn.
//
// This part decides; it knows no Vulkan (tests/test_metal_logic/bake_skip_test.cpp).

#include <algorithm>
#include <cstddef>
#include <cstdint>

namespace machlator::gfx::metal {

// A canvas: a power of two a side, all levels down to 1x1. The other conditions (format, usage) are the caller's.
constexpr bool bake_canvas_shape(uint64_t width, uint64_t height, uint64_t levels) {
    if (width == 0 || height == 0 || (width & (width - 1)) || (height & (height - 1))) return false;
    uint64_t n = 1;
    for (uint64_t side = std::max(width, height); side > 1; side >>= 1) ++n;
    return levels == n;
}

// A pass into level `level` of a texture whose image goes without its first `skip` levels.
struct RtShrink {
    uint64_t level = 0;  // the image's level
    uint32_t shift = 0;  // every coordinate of the pass is divided by 1 << shift
};
constexpr RtShrink rt_shrink(uint64_t level, uint32_t skip) {
    if (level >= skip) return {level - skip, 0};
    return {0, static_cast<uint32_t>(skip - level)};
}

// The compression draws of one command buffer whose results have not arrived anywhere yet. `count`: where the GPU reads the
// draw's vertex count from. Not thread-safe: one thread records a command buffer.
class ScratchDraws {
public:
    static constexpr size_t kMax = 24;  // the game copies right after each pass: one or two wait at a time

    // A new pass into the target's level: what was drawn there before is gone.
    void pass_begins(uint64_t image, uint32_t level) {
        drop([&](const Entry& e) { return e.image == image && e.level == level && !e.copied; });
    }
    void drawn(uint64_t image, uint32_t level, uint32_t* count) {
        if (!count) return;
        if (n_ == kMax) {  // the oldest stays drawn
            for (size_t i = 1; i < n_; ++i) entries_[i - 1] = entries_[i];
            --n_;
        }
        entries_[n_++] = {image, level, false, 0, 0, count};
    }
    // The level copied into a buffer. A second copy of the same picture: somebody else wants it, it stays drawn.
    void copied_out(uint64_t image, uint32_t level, uint64_t buffer, uint64_t offset) {
        drop([&](const Entry& e) { return e.copied && e.buffer == buffer && e.offset == offset; });  // overwritten
        drop([&](const Entry& e) { return e.copied && e.image == image && e.level == level; });
        for (size_t i = 0; i < n_; ++i) {
            Entry& e = entries_[i];
            if (e.image != image || e.level != level) continue;
            e.copied = true;
            e.buffer = buffer;
            e.offset = offset;
        }
    }
    // The buffer's bytes go into a level the texture does not have: the draws behind them draw nothing. Returns how many.
    uint32_t left_out(uint64_t buffer, uint64_t offset) {
        uint32_t spared = 0;
        drop([&](const Entry& e) {
            if (!e.copied || e.buffer != buffer || e.offset != offset) return false;
            *e.count = 0;
            ++spared;
            return true;
        });
        return spared;
    }
    // The buffer's bytes are used.
    void used(uint64_t buffer, uint64_t offset) {
        drop([&](const Entry& e) { return e.copied && e.buffer == buffer && e.offset == offset; });
    }
    size_t waiting() const { return n_; }

private:
    struct Entry {
        uint64_t image = 0;
        uint32_t level = 0;
        bool copied = false;
        uint64_t buffer = 0, offset = 0;
        uint32_t* count = nullptr;
    };
    template <typename F>
    void drop(F&& gone) {
        size_t keep = 0;
        for (size_t i = 0; i < n_; ++i) {
            if (!gone(entries_[i])) entries_[keep++] = entries_[i];
        }
        n_ = keep;
    }
    Entry entries_[kMax]{};
    size_t n_ = 0;
};

}  // namespace machlator::gfx::metal
