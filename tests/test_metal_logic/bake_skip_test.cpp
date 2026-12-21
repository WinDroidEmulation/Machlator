// bake_skip.hpp: which compression draws of a baked texture are spared, and how passes into a smaller canvas are placed.

#include <cstdio>

#include "graphics/metal/bake_skip.hpp"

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
    using namespace machlator::gfx::metal;

    check(bake_canvas_shape(2048, 4096, 13), "2048x4096 with all levels");
    check(bake_canvas_shape(1024, 1024, 11), "1024x1024 with all levels");
    check(!bake_canvas_shape(2048, 4096, 1), "no levels");
    check(!bake_canvas_shape(2048, 4096, 12), "one level short");
    check(!bake_canvas_shape(1280, 800, 11), "a screen");
    check(!bake_canvas_shape(0, 0, 1), "nothing");

    check(rt_shrink(0, 0).level == 0 && rt_shrink(0, 0).shift == 0, "an ordinary texture");
    check(rt_shrink(3, 0).level == 3 && rt_shrink(3, 0).shift == 0, "its level 3");
    check(rt_shrink(0, 3).level == 0 && rt_shrink(0, 3).shift == 3, "level 0 of a canvas without three levels");
    check(rt_shrink(3, 3).level == 0 && rt_shrink(3, 3).shift == 0, "its first real level");
    check(rt_shrink(5, 3).level == 2 && rt_shrink(5, 3).shift == 0, "a smaller level");

    {  // the game's order: pass, copy out, copy in, level by level through one large buffer
        ScratchDraws d;
        uint32_t count[4] = {4, 4, 4, 4};
        for (uint32_t level = 0; level < 4; ++level) {
            d.pass_begins(1, level);
            d.drawn(1, level, &count[level]);
            d.copied_out(1, level, 9, level * 100);
            if (level < 3) {
                check(d.left_out(9, level * 100) == 1, "a left-out level spares its draw");
            } else {
                d.used(9, level * 100);
                check(d.left_out(9, level * 100) == 0, "used: no longer spared");
            }
        }
        check(count[0] == 0 && count[1] == 0 && count[2] == 0 && count[3] == 4, "only the level that is there is drawn");
        check(d.waiting() == 0, "nothing waits");
    }
    {  // all passes first, then the copies
        ScratchDraws d;
        uint32_t a = 4, b = 4;
        d.drawn(1, 0, &a);
        d.drawn(1, 1, &b);
        d.copied_out(1, 0, 9, 0);
        d.copied_out(1, 1, 9, 100);
        check(d.left_out(9, 0) == 1 && a == 0 && b == 4, "each result its own draw");
        d.used(9, 100);
        check(b == 4, "the other is drawn");
    }
    {  // two draws in one pass
        ScratchDraws d;
        uint32_t a = 4, b = 4;
        d.drawn(1, 0, &a);
        d.drawn(1, 0, &b);
        d.copied_out(1, 0, 9, 0);
        check(d.left_out(9, 0) == 2 && a == 0 && b == 0, "both draws of the pass");
    }
    {  // copied twice: somebody else may read the first copy
        ScratchDraws d;
        uint32_t a = 4;
        d.drawn(1, 0, &a);
        d.copied_out(1, 0, 9, 0);
        d.copied_out(1, 0, 9, 500);
        check(d.left_out(9, 500) == 0 && d.left_out(9, 0) == 0 && a == 4, "a picture copied twice stays drawn");
    }
    {  // the target is drawn again before anybody copied it
        ScratchDraws d;
        uint32_t a = 4, b = 4;
        d.drawn(1, 0, &a);
        d.pass_begins(1, 0);
        d.drawn(1, 0, &b);
        d.copied_out(1, 0, 9, 0);
        check(d.left_out(9, 0) == 1 && a == 4 && b == 0, "only the newest picture is behind the copy");
    }
    {  // the next texture's picture in the same target, while the last one waits in the buffer
        ScratchDraws d;
        uint32_t a = 4, b = 4;
        d.drawn(1, 0, &a);
        d.copied_out(1, 0, 9, 0);
        d.pass_begins(1, 0);
        d.drawn(1, 0, &b);
        d.copied_out(1, 0, 9, 100);
        d.used(9, 100);
        check(b == 4, "the second is drawn");
    }
    {  // the buffer's place is written again
        ScratchDraws d;
        uint32_t a = 4, b = 4;
        d.drawn(1, 0, &a);
        d.copied_out(1, 0, 9, 0);
        d.drawn(2, 0, &b);
        d.copied_out(2, 0, 9, 0);
        check(d.left_out(9, 0) == 1 && a == 4 && b == 0, "what was overwritten in the buffer is not spared");
    }
    {  // more than it can hold
        ScratchDraws d;
        uint32_t c[ScratchDraws::kMax + 5];
        for (auto& v : c) v = 4;
        for (uint32_t i = 0; i < ScratchDraws::kMax + 5; ++i) d.drawn(1, i, &c[i]);
        check(d.waiting() == ScratchDraws::kMax, "full");
        d.copied_out(1, 0, 9, 0);
        check(d.left_out(9, 0) == 0 && c[0] == 4, "the oldest is forgotten and drawn");
        d.copied_out(1, ScratchDraws::kMax + 4, 9, 0);
        check(d.left_out(9, 0) == 1 && c[ScratchDraws::kMax + 4] == 0, "the newest is still known");
    }
    std::printf("bake_skip: %d checks, %d failed\n", g_checks, g_failed);
    return g_failed ? 1 : 0;
}
