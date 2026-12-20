// split_pass.hpp: which half of a target a pass draws, and the rectangles that go with it.
#include <cstdio>

#include "graphics/metal/split_pass.hpp"

using namespace machlator::gfx::metal;

static int g_failed = 0, g_checks = 0;
#define CHECK(c)                                                  \
    do {                                                          \
        ++g_checks;                                               \
        if (!(c)) {                                               \
            ++g_failed;                                           \
            std::printf("FAIL line %d: %s\n", __LINE__, #c);      \
        }                                                         \
    } while (0)

int main() {
    {  // whole pictures first, then the halves in turn
        SplitPassHistory h;
        for (uint64_t f = 100; f < 103; ++f) CHECK(h.next(7, f) == PassPart::Whole);
        PassPart last = h.next(7, 103);
        CHECK(last != PassPart::Whole);
        for (uint64_t f = 104; f < 140; ++f) {
            const PassPart p = h.next(7, f);
            CHECK(p != PassPart::Whole && p != last);
            last = p;
        }
        // a pause: everything the target holds may be old
        CHECK(h.next(7, 139 + SplitPassHistory::kMaxGap + 1) == PassPart::Whole);
        CHECK(h.next(7, 139 + SplitPassHistory::kMaxGap + 2) == PassPart::Whole);
    }
    {  // twice in one frame
        SplitPassHistory h;
        for (uint64_t f = 0; f < 6; ++f) h.next(1, f);
        CHECK(h.next(1, 5) == PassPart::Whole);
        CHECK(h.next(1, 6) == PassPart::Whole);
    }
    {  // two targets used in turn: both halves of each are drawn
        SplitPassHistory h;
        bool left[2] = {}, right[2] = {};
        for (uint64_t f = 0; f < 40; ++f) {
            const PassPart p = h.next(10 + f % 2, f);
            if (p == PassPart::Left) left[f % 2] = true;
            if (p == PassPart::Right) right[f % 2] = true;
        }
        CHECK(left[0] && right[0] && left[1] && right[1]);
    }
    {  // more targets than it remembers: whole, never a wrong half
        SplitPassHistory h;
        bool whole = true;
        for (uint64_t f = 0; f < 90; ++f) whole &= h.next(100 + f % 9, f) == PassPart::Whole;
        CHECK(whole);
    }
    {  // the halves cover the target once
        const PartRect l = part_rect(PassPart::Left, 513, 256), r = part_rect(PassPart::Right, 513, 256);
        CHECK(l.x == 0 && l.w == 256 && r.x == 256 && r.w == 257 && l.h == 256 && r.h == 256);
        const PartRect w = part_rect(PassPart::Whole, 512, 256);
        CHECK(w.x == 0 && w.w == 512 && w.h == 256);
    }
    {  // scissors
        const PartRect r = part_rect(PassPart::Right, 512, 256);
        PartRect c = cut_rect({0, 0, 512, 256}, r);
        CHECK(c.x == 256 && c.y == 0 && c.w == 256 && c.h == 256);
        c = cut_rect({200, 10, 100, 20}, r);
        CHECK(c.x == 256 && c.y == 10 && c.w == 44 && c.h == 20);
        c = cut_rect({0, 0, 256, 256}, r);
        CHECK(c.w == 0 && c.h == 0 && c.x == 256);
        c = cut_rect({300, 0, 4294967295u, 4294967295u}, r);
        CHECK(c.x == 300 && c.w == 212 && c.h == 256);
    }
    std::printf("split_pass: %d checks, %d failed\n", g_checks, g_failed);
    return g_failed ? 1 : 0;
}
