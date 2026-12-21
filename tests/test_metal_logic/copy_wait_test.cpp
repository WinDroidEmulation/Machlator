// copy_wait.hpp: which -waitUntilCompleted may be left out.

#include <cstdio>

#include "graphics/metal/copy_wait.hpp"

namespace {
int g_checks = 0, g_failed = 0;
void check(bool ok, const char* what) {
    ++g_checks;
    if (!ok) {
        ++g_failed;
        std::printf("FAILED: %s\n", what);
    }
}
}  // namespace

int main() {
    using machlator::gfx::metal::copy_wait_needed;
    using machlator::gfx::metal::kCopyWaitMaxBehind;
    check(!copy_wait_needed(1, false, 100, 99), "one texture copy, the GPU is right behind");
    check(!copy_wait_needed(6, false, 100, 100), "already done");
    check(!copy_wait_needed(1, false, 100, 140), "done long ago: later ones finished too");
    check(copy_wait_needed(0, false, 100, 99), "an empty command buffer is a way to wait for the queue");
    check(copy_wait_needed(1, true, 100, 99), "other work in it");
    check(copy_wait_needed(0, true, 100, 99), "only other work");
    check(copy_wait_needed(1, false, 0, 99), "never submitted");
    check(!copy_wait_needed(1, false, 1000 + kCopyWaitMaxBehind, 1000), "as far behind as allowed");
    check(copy_wait_needed(1, false, 1001 + kCopyWaitMaxBehind, 1000), "one further: the game waits");
    std::printf("copy_wait: %d checks, %d failed\n", g_checks, g_failed);
    return g_failed ? 1 : 0;
}
