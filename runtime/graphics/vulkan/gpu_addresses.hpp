#pragma once

// Which object a GPU address belongs to, or belonged to a moment ago: for the report after a GPU fault.
//
// VK_EXT_device_fault names addresses only. A buffer's address is known from vkGetBufferDeviceAddress, an image's is not,
// so a fault in image memory (a picture written after its memory was freed, say) could not be told from a pointer a
// shader computed wrongly. VkContext finds where each memory allocation begins (with a small buffer laid over it) and tells
// here which image lies where in it. Until 0.5.12 the ranges came from VK_EXT_device_address_binding_report: in both runs
// with it Qualcomm's driver answered a lost device without one address, in the three without it with 32 and 40.
//
// No Vulkan calls; tests/test_metal_logic/gpu_addresses_test.cpp runs it on the PC. Safe to call from any thread.

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <map>
#include <mutex>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace machlator::gfx::vk {

class GpuAddresses {
public:
    // What an image is; kept by handle, because the driver tells only type and handle.
    struct ImageInfo {
        uint32_t width = 0, height = 0, depth = 0, mips = 0, layers = 0, format = 0, usage = 0;
    };

    void bound(uint64_t base, uint64_t size, uint32_t type, uint64_t handle, bool internal, int64_t now_ms) {
        if (size == 0) return;
        std::lock_guard lock(mtx_);
        largest_ = std::max(largest_, size);
        live_.emplace(base, Range{base, size, handle, type, internal, now_ms, 0, {}});
        ++binds_;
    }
    void unbound(uint64_t base, uint64_t size, uint32_t type, uint64_t handle, int64_t now_ms) {
        std::lock_guard lock(mtx_);
        auto [it, end] = live_.equal_range(base);
        while (it != end && (it->second.type != type || it->second.handle != handle)) ++it;
        if (it == end) return;
        (void)size;
        Range r = it->second;
        live_.erase(it);
        r.until_ms = now_ms;
        if (auto im = images_.find(handle); im != images_.end() && type == kImage) r.image = im->second;
        if (gone_.size() < kGone) {
            gone_.push_back(r);
        } else {
            gone_[gone_next_] = r;
            gone_next_ = (gone_next_ + 1) % kGone;
        }
    }
    // A memory allocation that begins at `base`.
    void memory(uint64_t mem, uint64_t base, uint64_t size, int64_t now_ms) {
        bound(base, size, kMemory, mem, false, now_ms);
        std::lock_guard lock(mtx_);
        memory_[mem] = {base, size};
    }
    void memory_gone(uint64_t mem, int64_t now_ms) {
        std::pair<uint64_t, uint64_t> at;
        {
            std::lock_guard lock(mtx_);
            auto it = memory_.find(mem);
            if (it == memory_.end()) return;
            at = it->second;
            memory_.erase(it);
        }
        unbound(at.first, at.second, kMemory, mem, now_ms);
    }
    // An image bound at `offset` of that memory; nothing when the memory's address is not known.
    void image_at(uint64_t mem, uint64_t offset, uint64_t size, uint64_t handle, const ImageInfo& info, int64_t now_ms) {
        uint64_t base;
        {
            std::lock_guard lock(mtx_);
            auto it = memory_.find(mem);
            if (it == memory_.end()) return;
            base = it->second.first + offset;
            images_[handle] = info;
            image_place_[handle] = {base, size};
        }
        bound(base, size, kImage, handle, false, now_ms);
    }
    void image_gone(uint64_t handle, int64_t now_ms) {
        std::pair<uint64_t, uint64_t> at;
        {
            std::lock_guard lock(mtx_);
            auto it = image_place_.find(handle);
            if (it == image_place_.end()) return;
            at = it->second;
            image_place_.erase(it);
        }
        unbound(at.first, at.second, kImage, handle, now_ms);
        image_destroyed(handle);
    }
    // The image behind `handle`; a handle used again gets the new one's.
    void image(uint64_t handle, const ImageInfo& info) {
        std::lock_guard lock(mtx_);
        images_[handle] = info;
    }
    void image_destroyed(uint64_t handle) {
        std::lock_guard lock(mtx_);
        images_.erase(handle);
    }

    bool any() const {
        std::lock_guard lock(mtx_);
        return binds_ != 0;
    }
    uint64_t binds() const {
        std::lock_guard lock(mtx_);
        return binds_;
    }

    // One line: the live ranges that hold `addr`, then the ones gone last; with neither, the live one that ends nearest below it.
    std::string describe(uint64_t addr, int64_t now_ms) const {
        std::lock_guard lock(mtx_);
        std::string s;
        std::vector<const Range*> hits;
        for (auto it = live_.upper_bound(addr); it != live_.begin();) {
            --it;
            if (addr - it->first >= largest_) break;  // no range that begins here or lower reaches it
            if (addr - it->first < it->second.size) hits.push_back(&it->second);
        }
        for (size_t i = 0; i < hits.size() && i < 3; ++i) s += (s.empty() ? "in live " : "; in live ") + text(*hits[i], addr, now_ms);
        hits.clear();
        for (const Range& r : gone_) {
            if (addr >= r.base && addr - r.base < r.size) hits.push_back(&r);
        }
        std::sort(hits.begin(), hits.end(), [](const Range* a, const Range* b) { return a->until_ms > b->until_ms; });
        for (size_t i = 0; i < hits.size() && i < 3; ++i) s += (s.empty() ? "in FREED " : "; before that in FREED ") + text(*hits[i], addr, now_ms);
        if (!s.empty()) return s;
        const Range* below = nullptr;
        for (const auto& [base, r] : live_) {
            if (base > addr) break;
            if (!below || r.base + r.size > below->base + below->size) below = &r;
        }
        if (!below) return "in no object, below all of them";
        const Range& r = *below;
        char b[64];
        std::snprintf(b, sizeof(b), "in no object, now or lately; 0x%llx past the end of ",
                      static_cast<unsigned long long>(addr - (r.base + r.size)));
        return b + text(r, addr, now_ms);
    }

    static constexpr uint32_t kMemory = 8, kBuffer = 9, kImage = 10;  // VkObjectType
    static constexpr size_t kGone = 16384;

private:
    struct Range {
        uint64_t base = 0, size = 0, handle = 0;
        uint32_t type = 0;
        bool internal = false;
        int64_t since_ms = 0, until_ms = 0;
        ImageInfo image;
    };
    std::string text(const Range& r, uint64_t addr, int64_t now_ms) const {
        std::string name = r.type == kMemory ? "memory" : r.type == kBuffer ? "buffer" : r.type == kImage ? "image" : "object type " + std::to_string(r.type);
        if (r.internal) name = "driver's own " + name;
        ImageInfo im = r.image;
        if (r.type == kImage && r.until_ms == 0) {
            if (auto it = images_.find(r.handle); it != images_.end()) im = it->second;
        }
        char b[256];
        if (im.width != 0) {
            std::snprintf(b, sizeof(b), " %ux%ux%u mips %u layers %u VkFormat %u usage 0x%x", im.width, im.height, im.depth,
                          im.mips, im.layers, im.format, im.usage);
            name += b;
        }
        std::snprintf(b, sizeof(b), " [0x%llx +0x%llx) at +0x%llx, made %lld ms ago", static_cast<unsigned long long>(r.base),
                      static_cast<unsigned long long>(r.size), static_cast<unsigned long long>(addr - r.base),
                      static_cast<long long>(now_ms - r.since_ms));
        name += b;
        if (r.until_ms != 0) {
            std::snprintf(b, sizeof(b), ", freed %lld ms ago", static_cast<long long>(now_ms - r.until_ms));
            name += b;
        }
        return name;
    }

    mutable std::mutex mtx_;
    std::multimap<uint64_t, Range> live_;  // base address -> range; an object and the memory under it overlap
    std::vector<Range> gone_;              // ring of the last kGone
    size_t gone_next_ = 0;
    std::unordered_map<uint64_t, ImageInfo> images_;
    std::unordered_map<uint64_t, std::pair<uint64_t, uint64_t>> memory_, image_place_;  // handle -> address, size
    uint64_t largest_ = 0, binds_ = 0;
};

}  // namespace machlator::gfx::vk
