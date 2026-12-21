#pragma once
// Who holds these objects: the process's own writable memory is searched for pointers to a few given objects, then for
// pointers to what holds those, a few levels up. A holder is told by the tables of functions of the game's classes that
// lie in front of the pointer (an object of C++ starts with one), as addresses of the game's file, which its symbol table
// turns into names. For objects a game keeps piling up (metal_runtime_mem_resources.inl, start_holder_search).
//
// Memory is read through the kernel (process_vm_readv on ourselves), so a mapping that goes meanwhile is an error and not
// a fault. Pages that were never written are passed over (/proc/self/pagemap): a game reserves far more than it uses.
// Every address the search itself keeps is stored changed (`veil`), or it would find its own lists.
//
// Header only and without the rest of the runtime: tests/test_memory_holders runs it on a PC.

#include <sys/mman.h>
#include <sys/uio.h>
#include <unistd.h>

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <fcntl.h>
#include <functional>
#include <map>
#include <string>
#include <tuple>
#include <vector>

namespace machlator::holders {

constexpr uint64_t kVeil = 0x5A5A'A5A5'3C3C'C3C3ULL;
constexpr uint64_t veil(uint64_t address) { return address ^ kVeil; }  // and back

// How far in front of the pointer found the start of its object is looked for.
constexpr uint64_t kReach = 0x300;

struct Options {
    // The address in the game's file of an address in memory; 0 = not the game's code or data.
    std::function<uint64_t(uint64_t)> game_address;
    std::function<void(const std::string&)> line;  // one finding
    int levels = 3;
    size_t nodes_per_root = 24;  // of one level
    size_t lines_per_level = 12;
};

inline bool read_self(uint64_t at, void* out, size_t n) {
    iovec here{out, n};
    iovec there{reinterpret_cast<void*>(at), n};
    return at >= 0x10000 && ::process_vm_readv(::getpid(), &here, 1, &there, 1, 0) == static_cast<ssize_t>(n);
}

struct Region {
    uint64_t lo = 0, hi = 0;
};

// The process's private writable memory that can hold a game's objects. Left out: device memory and Android's Java heap.
inline std::vector<Region> writable_regions() {
    std::vector<Region> out;
    FILE* f = std::fopen("/proc/self/maps", "re");
    if (!f) return out;
    char line[1024];
    while (std::fgets(line, sizeof(line), f)) {
        unsigned long long lo = 0, hi = 0;
        char perms[8] = {};
        if (std::sscanf(line, "%llx-%llx %7s", &lo, &hi, perms) != 3) continue;
        if (perms[0] != 'r' || perms[1] != 'w' || perms[3] != 'p') continue;
        if (std::strstr(line, "/dev/") || std::strstr(line, "dalvik-") || std::strstr(line, "[anon:.art")) continue;
        out.push_back({lo, hi});
    }
    std::fclose(f);
    return out;
}

class Search {
public:
    explicit Search(Options o) : opt_(std::move(o)) {
        buffer_ = static_cast<uint8_t*>(::mmap(nullptr, kChunk, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0));
        if (buffer_ == MAP_FAILED) buffer_ = nullptr;
        pagemap_ = ::open("/proc/self/pagemap", O_RDONLY | O_CLOEXEC);
        const long page = ::sysconf(_SC_PAGESIZE);
        if (page > 0) page_ = static_cast<uint64_t>(page);
    }
    ~Search() {
        if (buffer_) ::munmap(buffer_, kChunk);
        if (pagemap_ >= 0) ::close(pagemap_);
    }
    Search(const Search&) = delete;
    Search& operator=(const Search&) = delete;

    // `roots`: the objects, veiled. Answers the bytes read over all levels.
    uint64_t run(const std::vector<uint64_t>& roots) {
        if (!buffer_ || roots.empty()) return 0;
        std::vector<Node> level;
        for (size_t i = 0; i < roots.size(); ++i) level.push_back({roots[i], static_cast<uint32_t>(i), ""});
        for (int depth = 1; depth <= opt_.levels && !level.empty(); ++depth) {
            level = step(level, depth, roots.size());
        }
        return read_bytes_;
    }

private:
    static constexpr size_t kChunk = 1 << 20;
    static constexpr size_t kFilterBits = 1 << 20;

    struct Node {
        uint64_t at = 0;    // veiled: where the pointer lies (level 0: the object itself)
        uint32_t root = 0;  // which of the objects it leads to
        std::string id;     // the finding it belongs to, "2.1"
    };
    struct Finding {
        std::vector<Node> nodes;
        std::vector<bool> roots;
        size_t distinct = 0;
    };

    static size_t filter_slot(uint64_t kib) { return static_cast<size_t>((kib * 0x9E37'79B9'7F4A'7C15ULL) >> 44); }

    // The tables of functions in front of the pointer at `at`, nearest first: "-0x8 0x106838808, -0x1b0 0x10683a300".
    std::string tables_before(uint64_t at) const {
        std::string out;
        int n = 0;
        uint64_t seen[3] = {};
        uint64_t words[kReach / 8 + 1];
        const uint64_t lo = at - kReach;
        const bool whole = read_self(lo, words, sizeof(words));
        for (uint64_t back = 8; back <= kReach && n < 3; back += 8) {
            uint64_t w = 0;
            if (whole) {
                w = words[(kReach - back) / 8];
            } else if (!read_self(at - back, &w, sizeof(w))) {
                break;
            }
            if ((w & 7) != 0) continue;
            const uint64_t table = opt_.game_address(w);
            if (table == 0) continue;
            uint64_t first = 0;
            if (!read_self(w, &first, sizeof(first)) || opt_.game_address(first) == 0) continue;  // not a table
            if (table == seen[0] || table == seen[1]) break;  // the next object of the same class: past the start of this one
            char one[48];
            std::snprintf(one, sizeof(one), "%s-0x%llx 0x%llx", n ? ", " : "", static_cast<unsigned long long>(back),
                          static_cast<unsigned long long>(table));
            out += one;
            seen[n++] = table;
        }
        return out.empty() ? "no table of the game's" : out;
    }

    std::vector<Node> step(const std::vector<Node>& from, int depth, size_t root_count) {
        const uint64_t reach = depth == 1 ? 0 : kReach;
        std::vector<Node> sorted = from;
        std::sort(sorted.begin(), sorted.end(), [](const Node& a, const Node& b) { return veil(a.at) < veil(b.at); });
        std::vector<uint64_t> filter(kFilterBits / 64, 0);
        for (const Node& n : sorted) {
            for (uint64_t k = (veil(n.at) - reach) >> 10; k <= veil(n.at) >> 10; ++k) {
                filter[filter_slot(k) / 64] |= 1ULL << (filter_slot(k) % 64);
            }
        }
        const uint64_t least = veil(sorted.front().at) - reach, most = veil(sorted.back().at);

        // What was found, by how it looks: the finding below it, the distance from the object's start and the tables.
        std::map<std::tuple<std::string, uint64_t, std::string>, Finding> found;
        std::vector<size_t> of_root(root_count, 0);
        uint64_t here = 0;
        const uint64_t stack = reinterpret_cast<uint64_t>(&here);
        const uint64_t own = reinterpret_cast<uint64_t>(buffer_);
        scan([&](uint64_t base, const uint64_t* words, size_t n) {
            for (size_t i = 0; i < n; ++i) {
                const uint64_t w = words[i];
                if (w < least || w > most || (w & (depth == 1 ? 7 : 15)) != 0) continue;
                const size_t slot = filter_slot(w >> 10);
                if (!(filter[slot / 64] >> (slot % 64) & 1)) continue;
                const uint64_t at = base + i * 8;
                if (at >= own && at < own + kChunk) continue;
                if (at > stack - (64 << 10) && at < stack + (64 << 10)) continue;
                auto it = std::lower_bound(sorted.begin(), sorted.end(), w,
                                           [](const Node& a, uint64_t v) { return veil(a.at) < v; });
                // Only the nearest one behind it is in the object it points to; the next are its neighbours in the heap.
                if (it == sorted.end() || veil(it->at) - w > reach) continue;
                for (const uint64_t nearest = it->at; it != sorted.end() && it->at == nearest; ++it) {
                    // A list inside the holder itself points at its own neighbours: that is not a level up.
                    if (depth > 1 && at >= w && at <= veil(it->at) + 8) continue;
                    if (of_root[it->root] >= opt_.nodes_per_root) continue;
                    ++of_root[it->root];
                    Finding& f = found[{it->id, veil(it->at) - w, tables_before(at)}];
                    if (f.roots.empty()) f.roots.resize(root_count);
                    if (!f.roots[it->root]) {
                        f.roots[it->root] = true;
                        ++f.distinct;
                    }
                    f.nodes.push_back({veil(at), it->root, ""});
                }
            }
        });

        std::vector<std::pair<const std::tuple<std::string, uint64_t, std::string>*, Finding*>> order;
        for (auto& [key, f] : found) order.push_back({&key, &f});
        std::sort(order.begin(), order.end(), [](const auto& a, const auto& b) {
            return a.second->distinct != b.second->distinct ? a.second->distinct > b.second->distinct
                                                            : a.second->nodes.size() > b.second->nodes.size();
        });
        std::vector<Node> next;
        for (size_t i = 0; i < order.size() && i < opt_.lines_per_level; ++i) {
            const auto& [below, distance, tables] = *order[i].first;
            Finding& f = *order[i].second;
            const std::string id = std::to_string(depth) + "." + std::to_string(i + 1);
            char head[160];
            if (depth == 1) {
                std::snprintf(head, sizeof(head), "%s: %zu of %zu objects, %zu pointers", id.c_str(), f.distinct, root_count,
                              f.nodes.size());
            } else {
                std::snprintf(head, sizeof(head), "%s holds %s (that pointer is 0x%llx into it): %zu of %zu objects, %zu pointers",
                              id.c_str(), below.c_str(), static_cast<unsigned long long>(distance), f.distinct, root_count,
                              f.nodes.size());
            }
            char where[40];
            std::snprintf(where, sizeof(where), " | one at 0x%llx", static_cast<unsigned long long>(veil(f.nodes.front().at)));
            opt_.line(std::string(head) + " | tables in front: " + tables + where);
            for (Node& n : f.nodes) {
                n.id = id;
                next.push_back(std::move(n));
            }
        }
        if (order.empty()) opt_.line("level " + std::to_string(depth) + ": nothing points there");
        return next;
    }

    // Which pages of [lo, lo + count pages) hold something (in memory or swapped out). False: not known.
    bool pages_in_use(uint64_t lo, size_t count, std::vector<bool>& used) const {
        std::vector<uint64_t> entries(count);
        const size_t bytes = count * 8;
        if (pagemap_ < 0 || ::pread(pagemap_, entries.data(), bytes, static_cast<off_t>(lo / page_ * 8)) != static_cast<ssize_t>(bytes)) {
            return false;
        }
        used.assign(count, false);
        for (size_t i = 0; i < count; ++i) used[i] = (entries[i] >> 62) != 0;
        return true;
    }

    template <typename F>
    void scan(F&& words) {
        std::vector<bool> used;
        for (const Region& r : writable_regions()) {
            for (uint64_t at = r.lo; at < r.hi; at += kChunk) {
                const size_t size = static_cast<size_t>(std::min<uint64_t>(kChunk, r.hi - at));
                const size_t pages = size / page_;
                if (!pages_in_use(at, pages, used)) {
                    if (r.hi - r.lo > (1ULL << 30)) break;  // a reservation, and nothing tells its pages apart
                    used.assign(pages, true);
                }
                for (size_t i = 0; i < pages;) {
                    if (!used[i]) {
                        ++i;
                        continue;
                    }
                    size_t end = i;
                    while (end < pages && used[end]) ++end;
                    const size_t bytes = (end - i) * page_;
                    if (read_self(at + i * page_, buffer_, bytes)) {
                        read_bytes_ += bytes;
                        words(at + i * page_, reinterpret_cast<const uint64_t*>(buffer_), bytes / 8);
                    }
                    i = end;
                }
            }
        }
    }

    Options opt_;
    uint8_t* buffer_ = nullptr;
    int pagemap_ = -1;
    uint64_t page_ = 4096;
    uint64_t read_bytes_ = 0;
};

}  // namespace machlator::holders
