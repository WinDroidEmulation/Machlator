#include "freed_memory.hpp"

#include <sys/mman.h>

#include <atomic>
#include <cstdint>
#include <cstdlib>
#include <ctime>
#include <deque>
#include <mutex>
#include <vector>

namespace {
std::atomic<uint64_t> g_mapped_frees{0};
std::atomic<uint64_t> g_kept_ranges{0};
std::atomic<uint64_t> g_refused_ranges{0};
}  // namespace

extern "C" void darwin_freed_memory_stats(uint64_t* mapped_frees, uint64_t* kept, uint64_t* refused) {
    if (mapped_frees) *mapped_frees = g_mapped_frees.load(std::memory_order_relaxed);
    if (kept) *kept = g_kept_ranges.load(std::memory_order_relaxed);
    if (refused) *refused = g_refused_ranges.load(std::memory_order_relaxed);
}

namespace machlator::darwin {

#if defined(__GLIBC__)
namespace {

struct Range {
    char* start;
    size_t bytes;
    int64_t freed_ns;
};

constexpr int64_t kKeepNs = 60'000'000'000;  // longer than an incremental GC cycle takes, even during a load
constexpr size_t kMostRanges = 4096;
constexpr size_t kIsMmapped = 2;  // glibc's IS_MMAPPED bit of a chunk's size

std::mutex g_mtx;
std::deque<Range>& kept() {
    static auto& q = *new std::deque<Range>;
    return q;
}

int64_t now_ns() {
    timespec ts{};
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return static_cast<int64_t>(ts.tv_sec) * 1'000'000'000 + ts.tv_nsec;
}

// glibc's chunk header is the two words before the pointer: prev_size, then the size with IS_MMAPPED set for a chunk
// that has a mapping of its own. That mapping starts prev_size bytes before the header and is prev_size + size long
// (malloc.c, munmap_chunk).
bool mapping_of(void* p, char** start, size_t* bytes) {
    const auto* header = static_cast<const size_t*>(p) - 2;
    if ((header[1] & kIsMmapped) == 0) return false;
    *start = reinterpret_cast<char*>(const_cast<size_t*>(header)) - header[0];
    *bytes = header[0] + (header[1] & ~size_t{7});
    return true;
}

void keep_readable(char* start, size_t bytes) {
    g_mapped_frees.fetch_add(1, std::memory_order_relaxed);
    void* r = mmap(start, bytes, PROT_READ, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE | MAP_FIXED_NOREPLACE, -1, 0);
    if (r == MAP_FAILED) {  // mapped again already, by someone else
        g_refused_ranges.fetch_add(1, std::memory_order_relaxed);
        return;
    }
    if (r != start) {  // a kernel before 4.17 takes the address as a hint only
        munmap(r, bytes);
        g_refused_ranges.fetch_add(1, std::memory_order_relaxed);
        return;
    }
    g_kept_ranges.fetch_add(1, std::memory_order_relaxed);
    const int64_t now = now_ns();
    std::vector<Range> expired;
    {
        std::lock_guard lock(g_mtx);
        auto& q = kept();
        q.push_back({start, bytes, now});
        while (!q.empty() && (q.size() > kMostRanges || now - q.front().freed_ns > kKeepNs)) {
            expired.push_back(q.front());
            q.pop_front();
        }
    }
    for (const Range& e : expired) munmap(e.start, e.bytes);
}

}  // namespace

void free_keeping_readable(void* p) {
    char* start = nullptr;
    size_t bytes = 0;
    if (!p || !mapping_of(p, &start, &bytes)) {
        std::free(p);
        return;
    }
    std::free(p);
    keep_readable(start, bytes);
}

void* realloc_keeping_readable(void* p, size_t size) {
    char* start = nullptr;
    size_t bytes = 0;
    const bool mapped = p && mapping_of(p, &start, &bytes);
    void* r = std::realloc(p, size);
    if (!mapped || (!r && size)) return r;  // a failed realloc leaves the block as it was
    char* now_start = nullptr;
    size_t now_bytes = 0;
    if (r != p || !mapping_of(r, &now_start, &now_bytes)) {
        keep_readable(start, bytes);  // moved (mremap) or freed (size 0): the old range is gone
    } else if (now_start == start && now_bytes < bytes) {
        keep_readable(start + now_bytes, bytes - now_bytes);  // shrunk in place: its end is gone
    }
    return r;
}

size_t freed_ranges_kept() {
    std::lock_guard lock(g_mtx);
    return kept().size();
}

#else

void free_keeping_readable(void* p) { std::free(p); }
void* realloc_keeping_readable(void* p, size_t size) { return std::realloc(p, size); }
size_t freed_ranges_kept() { return 0; }

#endif

}  // namespace machlator::darwin
