// Games of eON (Virtual Programming) that bring their own 32-bit x86 to arm64 translator, so that they run on Apple
// silicon without Rosetta (found with The Witcher: Enhanced Edition, 0.5.7 log). What the runtime does for any of them:
//
//  - eON puts the Windows program's 4 GiB at 1 << 46, fixed in its code in some 5800 places, and its translated code and
//    tables right below. An Android app usually has 39 address bits (512 GiB): the mapping fails, eON does not look, and
//    the first access to its heap ends the process. Where that address cannot be had, the whole arrangement is moved to
//    one that the phone has (eon_relocate.hpp), before any of the program's code runs.
//  - The translated code that comes with the game (Contents/Resources/eonJitArm64.cache, about 60 MB) holds the same
//    addresses. It is moved as eON reads it; the file stays as it is.

#include <sys/mman.h>
#include <unistd.h>

#include <atomic>
#include <cerrno>
#include <cstdint>
#include <cstring>
#include <mutex>
#include <vector>

#include "../../core/logger.hpp"
#include "../../game/engine_module.hpp"
#include "../../game/game_runner.hpp"
#include "../../graphics/vulkan/perf_hint.hpp"
#include "../../loader/dyld_compat.hpp"
#include "eon_port.hpp"
#include "eon_relocate.hpp"

namespace machlator::engines::eon {
namespace {

constexpr const char* kTag = "MLR_EON";

// Whether the kernel would map [at, at + size) now. Kernels before 4.17 take MAP_FIXED_NOREPLACE for a hint: the address
// tells.
bool can_map(uint64_t at, size_t size) {
    void* const want = reinterpret_cast<void*>(static_cast<uintptr_t>(at));
    void* const got = ::mmap(want, size, PROT_NONE,
                             MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE | 0x100000 /* MAP_FIXED_NOREPLACE */, -1, 0);
    if (got == MAP_FAILED) return false;
    ::munmap(got, size);
    return got == want;
}

bool choose_base(Move& m) {
    for (uint32_t bit = 38; bit >= 35; --bit) {
        m.bit = bit;
        if (can_map(m.base() - kWindowBelow, static_cast<size_t>(kWindowSize))) return true;
    }
    return false;
}

// Keeps the tables' and the program's 16 GiB of addresses until eON maps them itself (MAP_FIXED, over this): a driver
// or a thread's stack that came to lie there would be overwritten without a word. The translated code's 4 GiB stay free,
// eON asks for them by a hint.
void keep_window(const Move& m) {
    const uint64_t tables = m.address(uint64_t{kTablesUpper} << 32);
    void* const want = reinterpret_cast<void*>(static_cast<uintptr_t>(tables));
    const auto size = static_cast<size_t>(m.base() + (uint64_t{1} << 32) - tables);
    if (::mmap(want, size, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE | 0x100000, -1, 0) != want) {
        MLR_LOGW(kTag, "eON: its addresses could not be kept for it (errno %d)", errno);
    }
}

using ReadFn = ssize_t (*)(int, void*, size_t);
Move g_move;  // both written before the program runs
ReadFn g_read = nullptr;

// The file is read by one thread at the program's start; every other read only compares its size and descriptor.
std::mutex g_reads_mtx;
CacheReads g_reads;  // under g_reads_mtx, with the two below
ChunkStats g_stats;
size_t g_blocks = 0;
std::atomic<int> g_cache_fd{-1};  // g_reads.fd()

// The program's read(2).
ssize_t read_moving_cache(int fd, void* buf, size_t n) {
    const ssize_t got = g_read(fd, buf, n);
    if (n != sizeof(kCacheHeader) && fd != g_cache_fd.load(std::memory_order_relaxed)) [[likely]] return got;
    const int saved_errno = errno;
    {
        const std::lock_guard lock(g_reads_mtx);
        const bool was_open = g_reads.fd() >= 0;
        if (g_reads.is_block(fd, buf, n, got)) {
            if (move_chunk(static_cast<uint8_t*>(buf), n, g_move, g_stats)) {
                ++g_blocks;
            } else {
                MLR_LOGW(kTag, "Translated code: a block of %zu bytes has records this runtime does not know: left as it is "
                         "(eON will refuse it)", n);
            }
        }
        g_cache_fd.store(g_reads.fd(), std::memory_order_relaxed);
        if (was_open && g_reads.fd() < 0) {
            MLR_LOGI(kTag, "The game's translated code was moved while it was read: %zu blocks, %.1f MiB of code, %zu addresses "
                     "and %zu instructions", g_blocks, static_cast<double>(g_stats.code_bytes) / (1024.0 * 1024.0),
                     g_stats.pointers, g_stats.instructions);
            g_stats = {};
            g_blocks = 0;
        }
    }
    errno = saved_errno;
    return got;
}

// The image's pointers to the C library's `name` (its stubs jump through them).
std::vector<void**> import_slots(const loader::LoadedImage& img, const char* name) {
    std::vector<void**> out;
    const loader::ParsedImage& p = img.parsed;
    if (!p.has_symtab || !p.has_dysymtab) return out;
    if (uint64_t{p.dysymtab.indirectsymoff} + uint64_t{4} * p.dysymtab.nindirectsyms > p.slice_size ||
        uint64_t{p.symtab.symoff} + uint64_t{16} * p.symtab.nsyms > p.slice_size ||
        uint64_t{p.symtab.stroff} + p.symtab.strsize > p.slice_size) {
        return out;
    }
    const uint8_t* slice = p.slice_data();
    const auto* ind = reinterpret_cast<const uint32_t*>(slice + p.dysymtab.indirectsymoff);
    const auto* syms = reinterpret_cast<const macho::Nlist64*>(slice + p.symtab.symoff);
    const char* strs = reinterpret_cast<const char*>(slice + p.symtab.stroff);
    const size_t len = std::strlen(name) + 1;
    for (const loader::ParsedSegment& seg : p.segments) {
        for (const loader::ParsedSection& s : seg.sections) {
            const uint32_t type = s.flags & 0xFFu;
            if (type != 0x6 && type != 0x7) continue;  // S_NON_LAZY_SYMBOL_POINTERS, S_LAZY_SYMBOL_POINTERS
            for (uint64_t i = 0; i < s.size / 8; ++i) {
                const uint64_t k = uint64_t{s.reserved1} + i;
                if (k >= p.dysymtab.nindirectsyms) break;
                const uint32_t si = ind[k];
                if ((si & 0xC0000000u) != 0 || si >= p.symtab.nsyms) continue;  // LOCAL / ABS entries
                const uint32_t strx = syms[si].n_strx;
                if (strx >= p.symtab.strsize || len > p.symtab.strsize - strx) continue;
                if (std::memcmp(strs + strx, name, len) != 0) continue;
                if (void* at = img.vm_to_host(s.addr + 8 * i)) out.push_back(static_cast<void**>(at));
            }
        }
    }
    return out;
}

bool protect(void* at, size_t size, int prot) {
    const auto page = static_cast<uintptr_t>(getpagesize());
    const uintptr_t lo = reinterpret_cast<uintptr_t>(at) & ~(page - 1);
    const uintptr_t hi = (reinterpret_cast<uintptr_t>(at) + size + page - 1) & ~(page - 1);
    if (::mprotect(reinterpret_cast<void*>(lo), hi - lo, prot) == 0) return true;
    MLR_LOGE(kTag, "mprotect(0x%llx, %zu, %d) failed (errno %d)", static_cast<unsigned long long>(lo),
             static_cast<size_t>(hi - lo), prot, errno);
    return false;
}

void on_program_mapped(loader::LoadedImage& img, const game::RunnerConfig&) {
    if (!img.parsed.has_main || g_read) return;
    const loader::ParsedSection* strings = img.parsed.find_section("__TEXT", "__cstring");
    const loader::ParsedSection* text = img.parsed.find_section("__TEXT", "__text");
    const loader::ParsedSection* consts = img.parsed.find_section("__TEXT", "__const");
    if (!strings || !text || !consts) return;
    constexpr char kCacheName[] = "eonJitArm64.cache";
    const void* names = img.vm_to_host(strings->addr);
    auto* code = static_cast<uint32_t*>(img.vm_to_host(text->addr));
    auto* data = static_cast<uint8_t*>(img.vm_to_host(consts->addr));
    if (!names || !code || !data || !::memmem(names, strings->size, kCacheName, sizeof(kCacheName))) return;
    // The Windows program's first thread and eON's render thread: a frame is their work one after the other, and neither is
    // the process's main thread or makes Metal calls, so by itself the runtime saw only the one that presents.
    gfx::vk::perf_hint::add_frame_thread_prefix("G.Main");
    gfx::vk::perf_hint::add_frame_thread_prefix("E.d3d9");
    if (can_map(uint64_t{1} << kBuiltForBit, static_cast<size_t>(getpagesize()))) {
        MLR_LOGI(kTag, "eON with its own arm64 translator: this kernel maps the addresses it is built for, nothing is moved");
        return;
    }
    Move move;
    if (!choose_base(move)) {
        MLR_LOGE(kTag, "eON: no free 20 GiB of addresses for the Windows program's memory: the game will crash at its start");
        return;
    }
    // Everything is looked for first: a build that keeps its addresses in another way is left alone.
    struct Change {
        size_t at;
        uint32_t word;
    };
    std::vector<Change> changes;
    changes.reserve(8192);
    size_t found[5] = {};
    const size_t words = static_cast<size_t>(text->size / 4);
    for (size_t i = 0; i < words; ++i) {
        uint32_t moved;
        const Place what = move_instruction(code[i], i + 1 < words ? code[i + 1] : 0, move, moved);
        if (what == Place::kNone) continue;
        ++found[static_cast<size_t>(what)];
        changes.push_back({i, moved});
    }
    // The three tables' addresses, one after another: a static initializer copies them from here.
    uint64_t tables[3];
    for (uint32_t i = 0; i < 3; ++i) tables[i] = uint64_t{kTablesUpper + i} << 32;
    void* const table_list = ::memmem(data, consts->size, tables, sizeof(tables));
    const std::vector<void**> reads = import_slots(img, "_read");
    if (found[static_cast<size_t>(Place::kOrBase)] < 100 || found[static_cast<size_t>(Place::kUpperHalf)] == 0 ||
        !table_list || reads.empty()) {
        MLR_LOGW(kTag, "eON: this version keeps its addresses in another way (%zu / %zu / %zu / %zu places, tables %s, read %s): "
                 "not moved, the game will crash at its start", found[1], found[2], found[3], found[4],
                 table_list ? "found" : "not found", reads.empty() ? "not found" : "found");
        return;
    }
    // Both lie in __TEXT, r-x before and after. Made writable first, changed after: all or nothing.
    const bool text_open = protect(code, text->size, PROT_READ | PROT_WRITE);
    const bool list_open = protect(table_list, sizeof(tables), PROT_READ | PROT_WRITE);
    if (text_open && list_open) {
        for (const Change& c : changes) code[c.at] = c.word;
        for (uint64_t& t : tables) t = move.address(t);
        std::memcpy(table_list, tables, sizeof(tables));
    }
    protect(code, text->size, PROT_READ | PROT_EXEC);
    protect(table_list, sizeof(tables), PROT_READ | PROT_EXEC);
    if (!text_open || !list_open) return;
    __builtin___clear_cache(reinterpret_cast<char*>(code), reinterpret_cast<char*>(code + words));
    keep_window(move);
    g_move = move;
    g_read = reinterpret_cast<ReadFn>(*reads.front());
    for (void** slot : reads) {
        if (protect(slot, sizeof(void*), PROT_READ | PROT_WRITE)) *slot = reinterpret_cast<void*>(&read_moving_cache);
    }
    MLR_LOGI(kTag, "eON with its own arm64 translator: the Windows program's memory moved from 0x%llx, which this kernel does "
             "not map, to 0x%llx (%zu pointer, %zu address, %zu end and %zu range places, %zu read slots)",
             static_cast<unsigned long long>(uint64_t{1} << kBuiltForBit), static_cast<unsigned long long>(move.base()),
             found[1], found[2], found[3], found[4], reads.size());
}

game::ImageHookRegistration g_registration(&on_program_mapped);

}  // namespace

uint64_t guest_base() { return g_read ? g_move.base() : uint64_t{1} << kBuiltForBit; }

}  // namespace machlator::engines::eon
