// free_keeping_readable / realloc_keeping_readable (runtime/darwin/freed_memory.hpp): a freed block that glibc had mapped stays readable, as
// on macOS. Runs on any glibc Linux:
//
//     g++ -std=c++20 -O1 tests/test_darwin/freed_memory_test.cpp runtime/darwin/freed_memory.cpp -o freed && ./freed
//
// Each case runs in a child process, so a read of an unmapped page fails that case instead of the test.
#include <sys/mman.h>
#include <sys/wait.h>
#include <unistd.h>

#include <cstdio>
#include <cstdlib>

#include "../../runtime/darwin/freed_memory.hpp"

using machlator::darwin::freed_ranges_kept;
using machlator::darwin::free_keeping_readable;
using machlator::darwin::realloc_keeping_readable;

static int g_bad = 0, g_n = 0;
static void check(bool ok, const char* what) {
    ++g_n;
    if (!ok) ++g_bad;
    std::printf("%s %s\n", ok ? "ok  " : "FAIL", what);
}

constexpr size_t kBlock = 256 << 10;  // DREDGE's Mono root

// Fills a fresh block, lets `release` take it, then reads every page of it. 0: all read as zero; 1: read, not blank.
static int child(void (*release)(void*)) {
    const pid_t pid = fork();
    if (pid == 0) {
        auto* p = static_cast<volatile unsigned char*>(std::malloc(kBlock));
        for (size_t i = 0; i < kBlock; i += 4096) p[i] = 1;
        release(const_cast<unsigned char*>(p));
        unsigned sum = 0;
        for (size_t i = 0; i < kBlock; i += 4096) sum += p[i];
        _exit(sum == 0 ? 0 : 1);
    }
    int status = 0;
    waitpid(pid, &status, 0);
    return WIFEXITED(status) ? WEXITSTATUS(status) : -WTERMSIG(status);
}

static void moved_by_realloc(void* p) {
    // A page held right after the block's mapping (glibc's chunk header gives its end): mremap cannot grow it in place,
    // so the block moves and its old range goes.
    const auto* header = static_cast<const size_t*>(p) - 2;
    char* end = reinterpret_cast<char*>(const_cast<size_t*>(header)) + (header[1] & ~size_t{7});
    mmap(end, 4096, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED_NOREPLACE, -1, 0);
    void* q = realloc_keeping_readable(p, 4u << 20);
    if (!q || q == p) _exit(3);
}

int main() {
    check(child(&std::free) < 0, "glibc's free unmaps a freed 256 KiB block (what the game's free must not do)");
    check(child(&free_keeping_readable) == 0, "free_keeping_readable: the freed block reads as blank memory");
    check(child(&moved_by_realloc) == 0, "realloc_keeping_readable: the old range of a moved block reads as blank memory");

    void* small = std::malloc(64);
    const size_t before = freed_ranges_kept();
    free_keeping_readable(small);
    check(freed_ranges_kept() == before, "free_keeping_readable of a small block keeps nothing");

    uint64_t frees_before = 0, kept_before = 0, refused_before = 0;
    darwin_freed_memory_stats(&frees_before, &kept_before, &refused_before);
    void* big = std::malloc(kBlock);
    free_keeping_readable(big);
    check(freed_ranges_kept() == before + 1, "free_keeping_readable of a mapped block keeps its range");
    uint64_t frees = 0, kept = 0, refused = 0;
    darwin_freed_memory_stats(&frees, &kept, &refused);
    check(frees == frees_before + 1 && kept == kept_before + 1 && refused == refused_before,
          "the run's counts: one mapped free, one range kept");

    void* grown = realloc_keeping_readable(nullptr, 100);
    grown = realloc_keeping_readable(grown, 200);
    check(grown != nullptr, "realloc_keeping_readable of a heap block");
    free_keeping_readable(grown);

    std::printf("%d/%d\n", g_n - g_bad, g_n);
    return g_bad ? 1 : 0;
}
