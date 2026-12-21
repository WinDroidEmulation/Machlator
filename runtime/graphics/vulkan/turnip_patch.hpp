#pragma once

// Changes one bit of what Turnip tells the GPU about pixel shaders, in the runtime's private copy of the driver file and
// before it is loaded (vk_unique_dlopen.hpp writes that copy anyway; the user's file stays as it is). A test for games
// that lose the GPU on Turnip, off by default:
//   MACHLATOR_TURNIP_NO_OVERLAP=1  SP_PS_CNTL_0.INOUTREGOVERLAP off
//   MACHLATOR_TURNIP_ONE_WAVE=1    the same, and SP_PS_CNTL_0.THREADMODE = SINGLE: one pixel wave at a time on a core (slow)
// Why: Resident Evil Village on an Adreno 825 (v27) faults at addresses that look like pixel coordinates, in the only two
// pixel shaders that take all 48 registers. The suspicion, not proven, is that the inputs of a new wave land in registers
// of a running one. Turnip always sets the overlap bit (tu6_emit_xs) and no TU_DEBUG flag clears it.
//
// How: tu6_emit_xs makes the register's number with `movz wN, #0xa980` and the bit with `orr wD, wS, #0x1000000` within
// the next instructions, once for each of its three generations (A6xx, A7xx, A8xx). So it is in the seven builds looked
// at (v26.2.0 - v27.0.0 of 2026-12-20, two authors). A driver where any of these places looks different is left alone.
//
// Needs nothing but <string.h>: it is part of the hook library, and tests/test_metal_logic/turnip_patch_test.cpp runs it.

#include <stddef.h>
#include <stdint.h>
#include <string.h>

namespace machlator::gfx::vk::turnip_patch {

enum class Waves : uint32_t { kAsDriver = 0, kNoOverlap = 1, kOneWave = 2 };

constexpr uint32_t kMovzPsCntl0 = 0x52800000u | (0xa980u << 5);  // movz wN, #0xa980 (N in the low five bits)
constexpr uint32_t kOrrBit24 = 0x32080000u;                      // orr wD, wS, #0x1000000
constexpr uint32_t kOrrBit0 = 0x32000000u;                       // orr wD, wS, #1
constexpr uint32_t kMovReg = 0x2A0003E0u;                        // mov wD, wM = orr wD, wzr, wM
constexpr size_t kReach = 24;                                    // instructions after the movz (19 is the farthest seen)
constexpr int kMaxPlaces = 8;

template <typename T>
T get(const unsigned char* buf, size_t at) {
    T v;
    memcpy(&v, buf + at, sizeof(v));
    return v;
}

// Patches the image in `buf`. Returns the number of places changed; 0 = nothing was touched, *seen tells how many places
// make the register's number.
inline int apply(unsigned char* buf, size_t size, Waves mode, int* seen) {
    *seen = 0;
    if (mode == Waves::kAsDriver) return 0;
    if (size < 64 || memcmp(buf, "\x7f" "ELF\x02", 5) != 0) return 0;
    const uint64_t phoff = get<uint64_t>(buf, 32);
    const uint16_t phentsize = get<uint16_t>(buf, 54), phnum = get<uint16_t>(buf, 56);
    if (phentsize < 56 || phoff > size || static_cast<uint64_t>(phentsize) * phnum > size - phoff) return 0;
    size_t at[kMaxPlaces];
    int n = 0;
    for (unsigned i = 0; i < phnum; ++i) {
        const size_t ph = static_cast<size_t>(phoff) + i * static_cast<size_t>(phentsize);
        if (get<uint32_t>(buf, ph) != 1 /* PT_LOAD */ || !(get<uint32_t>(buf, ph + 4) & 1u /* PF_X */)) continue;
        const uint64_t off = get<uint64_t>(buf, ph + 8), len = get<uint64_t>(buf, ph + 32);
        if (off > size || len > size - off || (off & 3)) return 0;
        const size_t words = static_cast<size_t>(len / 4);
        const auto word = [&](size_t k) { return get<uint32_t>(buf, static_cast<size_t>(off) + k * 4); };
        for (size_t k = 0; k < words; ++k) {
            if ((word(k) & ~31u) != kMovzPsCntl0) continue;
            ++*seen;
            int found = 0;
            for (size_t j = k + 1; j < words && j <= k + kReach; ++j) {
                if ((word(j) & ~0x3FFu) != kOrrBit24) continue;
                if (++found == 1 && n < kMaxPlaces) at[n] = static_cast<size_t>(off) + j * 4;
            }
            if (found != 1 || n == kMaxPlaces) return 0;  // not the code this was written for
            ++n;
        }
    }
    for (int i = 0; i < n; ++i) {
        const uint32_t w = get<uint32_t>(buf, at[i]), rd = w & 31u, rs = (w >> 5) & 31u;
        const uint32_t to = mode == Waves::kOneWave ? (kOrrBit0 | rs << 5 | rd) : (kMovReg | rs << 16 | rd);
        memcpy(buf + at[i], &to, sizeof(to));
    }
    return n;
}

}  // namespace machlator::gfx::vk::turnip_patch
