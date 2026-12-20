#pragma once

// A pass the game draws whole in every frame although its picture hardly changes from one to the next (an environment
// map for reflections), drawn one half per frame instead: the left half in one, the right half in the next. The other
// half keeps what the frame before left there. Only for passes a game's profile names (set_split_pass, metal_api.hpp).
//
// This part decides which half; it knows no Vulkan (tests/test_metal_logic/split_pass_test.cpp).

#include <cstddef>
#include <cstdint>

namespace machlator::gfx::metal {

enum class PassPart : uint32_t { Whole = 0, Left = 1, Right = 2 };

// What the next pass into a target has to draw. Whole when nothing can be relied on: the target is new, was not drawn in
// the last kMaxGap frames (a loading screen, a game that draws it on demand), or is drawn a second time in one frame
// (then it is not "the same picture again").
class SplitPassHistory {
public:
    static constexpr uint64_t kMaxGap = 4;  // frames
    static constexpr uint32_t kWholeFirst = 3;

    PassPart next(uint64_t target, uint64_t frame) {
        Entry* e = nullptr;
        Entry* oldest = &entries_[0];
        for (Entry& c : entries_) {
            if (c.target == target && c.drawn != 0) e = &c;
            if (c.frame < oldest->frame) oldest = &c;
        }
        if (!e) {
            *oldest = {target, frame, 1, false};
            return PassPart::Whole;
        }
        const bool steady = frame > e->frame && frame - e->frame <= kMaxGap;
        e->frame = frame;
        if (!steady) {
            e->drawn = 1;
            return PassPart::Whole;
        }
        if (e->drawn < kWholeFirst) {
            ++e->drawn;
            return PassPart::Whole;
        }
        e->right = !e->right;
        return e->right ? PassPart::Right : PassPart::Left;
    }

private:
    struct Entry {
        uint64_t target = 0;
        uint64_t frame = 0;
        uint32_t drawn = 0;  // whole pictures in a row, up to kWholeFirst
        bool right = false;
    };
    Entry entries_[8]{};
};

struct PartRect {
    int32_t x = 0, y = 0;
    uint32_t w = 0, h = 0;
};

// The columns of `part`. The right half takes the odd column.
inline PartRect part_rect(PassPart part, uint32_t width, uint32_t height) {
    const uint32_t half = width / 2;
    if (part == PassPart::Left) return {0, 0, half, height};
    if (part == PassPart::Right) return {static_cast<int32_t>(half), 0, width - half, height};
    return {0, 0, width, height};
}

// `r` cut to `to`; nothing in common = an empty rectangle inside `to`.
inline PartRect cut_rect(const PartRect& r, const PartRect& to) {
    const int64_t x0 = r.x > to.x ? r.x : to.x;
    const int64_t y0 = r.y > to.y ? r.y : to.y;
    const int64_t rx1 = static_cast<int64_t>(r.x) + r.w, tx1 = static_cast<int64_t>(to.x) + to.w;
    const int64_t ry1 = static_cast<int64_t>(r.y) + r.h, ty1 = static_cast<int64_t>(to.y) + to.h;
    const int64_t x1 = rx1 < tx1 ? rx1 : tx1;
    const int64_t y1 = ry1 < ty1 ? ry1 : ty1;
    if (x1 <= x0 || y1 <= y0) return {to.x, to.y, 0, 0};
    return {static_cast<int32_t>(x0), static_cast<int32_t>(y0), static_cast<uint32_t>(x1 - x0), static_cast<uint32_t>(y1 - y0)};
}

}  // namespace machlator::gfx::metal
