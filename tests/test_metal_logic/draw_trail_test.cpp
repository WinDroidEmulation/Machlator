// draw_trail.hpp: which draw a lost GPU stopped in.

#include <cstdio>

#include "graphics/metal/draw_trail.hpp"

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
    using machlator::gfx::metal::draw_trail::find_stop;
    using machlator::gfx::metal::draw_trail::Mark;
    check(find_stop({}).marks.empty(), "nothing recorded");
    check(find_stop({{5, 1, 0, 1, true}, {6, 2, 0, 2, true}}).marks.empty(), "everything arrived");
    check(find_stop({{5, 1, 0, 1, true}, {0, 2, 0, 2, false}}).marks.empty(), "a command buffer still being recorded");
    {
        const auto s = find_stop({{6, 3, 0, 4, false}, {5, 1, 0, 1, true}, {5, 1, 0, 3, false}, {5, 1, 0, 2, true}});
        check(s.marks.size() == 3 && s.marks[0].submit == 5, "the first unfinished command buffer, not a later one");
        check(s.first_open == 2 && s.marks[s.first_open].seq == 3 && s.landed == 2 && s.in_order(), "its first open draw");
    }
    {
        // Two threads record sub-encoders 1 and 2 at the same time: the numbers are mixed, the GPU runs 1 before 2.
        const auto s = find_stop({{9, 7, 1, 10, true}, {9, 7, 2, 11, false}, {9, 7, 1, 12, false}, {9, 7, 2, 13, false}});
        check(s.marks[s.first_open].seq == 12 && s.in_order(), "sub-encoders in the order the GPU runs them");
    }
    {
        // The pass recorded later may have the smaller numbers when another thread was faster.
        const auto s = find_stop({{9, 8, 0, 20, false}, {9, 7, 0, 21, true}, {9, 7, 0, 22, true}});
        check(s.marks[s.first_open].seq == 20 && s.first_open == 2, "passes before numbers");
    }
    {
        const auto s = find_stop({{9, 1, 0, 1, true}, {9, 1, 0, 2, false}, {9, 1, 0, 3, true}});
        check(s.first_open == 1 && !s.in_order(), "a gap is reported as uncertain");
    }
    {
        const auto s = find_stop({{9, 1, 0, 1, false}, {9, 1, 0, 2, false}});
        check(s.first_open == 0 && s.landed == 0 && s.in_order(), "not even the first one");
    }
    std::printf("draw_trail: %d checks, %d failed\n", g_checks, g_failed);
    return g_failed ? 1 : 0;
}
