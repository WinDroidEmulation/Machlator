#pragma once

// Draw trail: which draw did the GPU stop in? The GPU writes a number into memory after every draw; here is the choice of
// the draw from the numbers that arrived. Without Vulkan, tested on the PC (tests/test_metal_logic/draw_trail_test.cpp).

#include <algorithm>
#include <cstdint>
#include <tuple>
#include <vector>

namespace machlator::gfx::metal::draw_trail {

struct Mark {
    uint64_t submit = 0;  // submission number of its command buffer, 0 = not submitted
    uint32_t pass = 0;    // render passes in the order they were begun
    uint32_t sub = 0;     // sub-encoder of a parallel pass, in the order the GPU runs them
    uint32_t seq = 0;     // the number the GPU writes; grows within one encoder
    bool landed = false;
};

struct Stop {
    std::vector<Mark> marks;  // of the command buffer the GPU stopped in, in the order the GPU runs them; empty = none
    size_t first_open = 0;    // the first one whose number did not arrive
    size_t landed = 0;
    bool in_order() const { return landed == first_open; }  // nothing after the first open one arrived
};

// The GPU runs command buffers in submission order: it stopped in the first one that lacks a number.
inline Stop find_stop(const std::vector<Mark>& all) {
    uint64_t submit = UINT64_MAX;
    for (const Mark& m : all) {
        if (m.submit != 0 && !m.landed) submit = std::min(submit, m.submit);
    }
    Stop s;
    if (submit == UINT64_MAX) return s;
    for (const Mark& m : all) {
        if (m.submit == submit) s.marks.push_back(m);
    }
    std::sort(s.marks.begin(), s.marks.end(), [](const Mark& a, const Mark& b) {
        return std::tie(a.pass, a.sub, a.seq) < std::tie(b.pass, b.sub, b.seq);
    });
    s.first_open = s.marks.size();
    for (size_t i = 0; i < s.marks.size(); ++i) {
        if (s.marks[i].landed) {
            ++s.landed;
        } else if (s.first_open == s.marks.size()) {
            s.first_open = i;
        }
    }
    return s;
}

}  // namespace machlator::gfx::metal::draw_trail
