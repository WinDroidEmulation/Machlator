#pragma once

// -[MTLCommandBuffer waitUntilCompleted] of a command buffer that only copied textures into textures.
//
// A game that streams textures makes a new one for every change of size, copies the old levels over and waits for the GPU
// before it drops the old one. Here nothing depends on that wait: what the game released lives until the GPU is past it
// (RetireTicket), the CPU's next write to the texture (replaceRegion:) is a copy in queue order, and getBytes: waits by
// itself. No Man's Sky does it 1000-2400 times per 10 s while a world loads, and its main thread stood in those waits for
// up to 5.7 of the 10 s, behind whatever else the GPU had to do (2026-12-20, log 104716).
//
// Only for a game whose profile asks for it (skip_texture_copy_waits, metal_api.hpp): Metal's queue is in order, so a game
// may also use such a wait to know that earlier command buffers are done, and the runtime cannot see that.
//
// This part decides; it knows no Vulkan (tests/test_metal_logic/copy_wait_test.cpp).

#include <cstdint>

namespace machlator::gfx::metal {

// So many submissions may be under way when a wait is left out; with more the game does wait, so that it cannot run ahead
// of the GPU without end (each of them keeps its command buffer and the textures it replaced).
constexpr uint64_t kCopyWaitMaxBehind = 128;

// `copies`: texture -> texture copies the command buffer holds; `other_work`: anything else is in it, or somebody is to be
// told when it is done. `seq` is its submission number (0: never submitted), `completed` the last one the GPU finished.
constexpr bool copy_wait_needed(uint32_t copies, bool other_work, uint64_t seq, uint64_t completed) {
    if (copies == 0 || other_work || seq == 0) return true;
    return seq > completed && seq - completed > kCopyWaitMaxBehind;
}

}  // namespace machlator::gfx::metal
