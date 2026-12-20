// GpuAddresses (runtime/graphics/vulkan/gpu_addresses.hpp) on a PC: live and freed ranges, overlap of an object with its
// memory, handles used again, the ring's end, several threads.

#include <cstdio>
#include <string>
#include <thread>
#include <vector>

#include "../../runtime/graphics/vulkan/gpu_addresses.hpp"

using machlator::gfx::vk::GpuAddresses;

static int g_bad = 0;
static void has(const std::string& s, const char* part, bool want = true) {
    if ((s.find(part) != std::string::npos) != want) {
        std::printf("FAILED: %s '%s' in: %s\n", want ? "no" : "unexpected", part, s.c_str());
        ++g_bad;
    }
}

int main() {
    constexpr uint32_t M = GpuAddresses::kMemory, I = GpuAddresses::kImage, B = GpuAddresses::kBuffer;
    GpuAddresses a;
    if (a.any()) ++g_bad;
    has(a.describe(0x1000, 5), "in no object, below");
    a.bound(0x100000, 0x100000, M, 1, false, 10);
    a.bound(0x110000, 0x8000, I, 7, false, 11);
    a.image(7, {64, 32, 1, 3, 2, 44, 0x97});
    a.bound(0x118000, 0x100, B, 9, false, 12);
    std::string s = a.describe(0x110040, 111);
    has(s, "in live image 64x32x1 mips 3 layers 2 VkFormat 44 usage 0x97");
    has(s, "at +0x40, made 100 ms ago");
    has(s, "in live memory");
    has(a.describe(0x118010, 111), "in live buffer");
    has(a.describe(0x118010, 111), "image", false);
    has(a.describe(0x118100, 111), "buffer", false);
    has(a.describe(0x200010, 111), "0x10 past the end of memory");

    // Freed: the image goes, then the memory; the handle comes back as another picture.
    a.unbound(0x110000, 0x8000, I, 7, 200);
    a.image_destroyed(7);
    a.image(7, {1, 1, 1, 1, 1, 9, 0});
    a.bound(0x900000, 0x100, I, 7, true, 210);
    s = a.describe(0x110040, 250);
    has(s, "in live memory");
    has(s, "before that in FREED image 64x32x1");
    has(s, "freed 50 ms ago");
    has(a.describe(0x900001, 250), "in live driver's own image 1x1x1");
    a.unbound(0x100000, 0x100000, M, 1, 220);
    has(a.describe(0x110040, 250), "in FREED memory");
    a.unbound(0x100000, 0x100000, M, 1, 221);  // twice: nothing
    a.unbound(0x5, 1, M, 1, 221);              // unknown: nothing

    // Memory and the images in it.
    GpuAddresses m;
    m.memory(1, 0x4000000000, 0x1000000, 10);
    m.image_at(1, 0x200000, 0x80000, 5, {512, 256, 1, 1, 1, 97, 0x1f}, 20);
    m.image_at(2, 0, 0x80000, 6, {1, 2, 3, 4, 5, 6, 7}, 20);  // memory nobody told of
    has(m.describe(0x4000200040, 30), "in live image 512x256x1 mips 1 layers 1 VkFormat 97 usage 0x1f [0x4000200000 +0x80000) at +0x40");
    has(m.describe(0x4000280000, 30), "image", false);
    m.image_gone(5, 40);
    m.image_gone(5, 41);
    m.image_gone(6, 41);
    has(m.describe(0x4000200040, 50), "in FREED image 512x256x1");
    has(m.describe(0x4000200040, 50), "in live memory");
    m.memory_gone(1, 60);
    m.memory_gone(1, 61);
    has(m.describe(0x4000000000, 70), "in FREED memory");
    has(m.describe(0x4000200040, 70), "in live", false);

    // The ring forgets the oldest.
    for (uint64_t i = 0; i < GpuAddresses::kGone; ++i) {
        a.bound(0x10000000 + i * 0x1000, 0x1000, B, 100 + i, false, 300);
        a.unbound(0x10000000 + i * 0x1000, 0x1000, B, 100 + i, 301);
    }
    has(a.describe(0x110040, 400), "FREED", false);
    has(a.describe(0x10000000, 400), "in FREED buffer");

    std::vector<std::thread> t;
    for (uint64_t n = 0; n < 4; ++n) {
        t.emplace_back([&a, n] {
            for (uint64_t i = 0; i < 3000; ++i) {
                const uint64_t base = (n + 1) << 32 | i << 12;
                a.bound(base, 0x800, I, base, false, 500);
                a.image(base, {8, 8, 1, 1, 1, 37, 0});
                if (i % 500 == 0) (void)a.describe(base, 501);
                a.unbound(base, 0x800, I, base, 502);
                a.image_destroyed(base);
            }
        });
    }
    for (auto& x : t) x.join();
    has(a.describe((1ull << 32) | (2999ull << 12), 600), "in FREED image 8x8x1");
    std::printf(g_bad ? "%d FAILED\n" : "gpu_addresses: all passed\n", g_bad);
    return g_bad != 0;
}
