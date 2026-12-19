// map_stub_pool: a free gap anywhere in branch reach of the sites, off the 1 MiB steps the old search tried.
// Build: g++ -std=c++20 -O1 tests/test_loader/stub_pool_test.cpp runtime/game/stub_pool.cpp -o stub_pool_test

#include <sys/mman.h>
#include <unistd.h>

#include <cstdint>
#include <cstdio>

#include "../../runtime/game/stub_pool.hpp"

using machlator::game::map_stub_pool;

static int g_n = 0, g_bad = 0;

static void check(bool ok, const char* what) {
    ++g_n;
    if (!ok) ++g_bad;
    std::printf("%s %s\n", ok ? "ok  " : "FAIL", what);
}

int main() {
    constexpr uintptr_t kMiB = 1u << 20;
    const uintptr_t page = static_cast<uintptr_t>(getpagesize());
    // 512 MiB taken around a 10 MiB "image" at +200 MiB: everything in reach of its sites is mapped but one hole.
    void* r = mmap(nullptr, 512 * kMiB, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0);
    if (r == MAP_FAILED) {
        std::printf("FAIL reserve 512 MiB\n");
        return 1;
    }
    const auto base = (reinterpret_cast<uintptr_t>(r) + kMiB - 1) & ~(kMiB - 1);
    const uintptr_t lo = base + 200 * kMiB, hi = base + 210 * kMiB;
    const uintptr_t hole = base + 150 * kMiB + 3 * page;  // not on a 1 MiB step from the image
    munmap(reinterpret_cast<void*>(hole), 2 * page);

    check(map_stub_pool(lo, hi, 4 * page) == nullptr, "no pool larger than the only free gap in reach");

    uint32_t* pool = map_stub_pool(lo, hi, 2 * page);
    check(reinterpret_cast<uintptr_t>(pool) == hole, "the pool takes the one free gap in reach");
    if (pool) {
        pool[0] = 0xd503201fu;  // nop
        check(pool[0] == 0xd503201fu, "the pool is writable");
    }
    check(map_stub_pool(lo, hi, 2 * page) == nullptr, "the gap, once taken, is not offered again");

    // The hole free again, 150 MiB below sites at +300 MiB; above them the reservation goes on past +428 MiB.
    munmap(reinterpret_cast<void*>(hole), 2 * page);
    check(map_stub_pool(base + 300 * kMiB, base + 301 * kMiB, 2 * page) == nullptr, "no pool out of branch reach");

    std::printf("%d/%d\n", g_n - g_bad, g_n);
    return g_bad ? 1 : 0;
}
