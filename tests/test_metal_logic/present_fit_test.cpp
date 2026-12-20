// present_fit.hpp: the picture's place on a surface of another shape.
#include <cmath>
#include <cstdio>

#include "graphics/metal/present_fit.hpp"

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

static bool is(const PicturePlace& p, uint32_t w, uint32_t h, int32_t x, int32_t y) {
    if (p.w == w && p.h == h && p.x == x && p.y == y) return true;
    std::printf("  got %ux%u at (%d,%d)\n", p.w, p.h, p.x, p.y);
    return false;
}

int main() {
    using F = ScreenFill;
    // No Man's Sky at 16:10 on a 1576x720 surface (log 225651, 2026-12-19)
    CHECK(is(place_picture(1280, 800, 1576, 720, F::Fit), 1152, 720, 212, 0));
    CHECK(is(place_picture(1280, 800, 1576, 720, F::Stretch), 1576, 720, 0, 0));
    const PicturePlace c = place_picture(1280, 800, 1576, 720, F::Crop);
    CHECK(is(c, 1576, 985, 0, -132));
    PictureBlit b = picture_blit(c, 1280, 800, 1576, 720);
    CHECK(b.dx0 == 0 && b.dx1 == 1576 && b.dy0 == 0 && b.dy1 == 720);
    CHECK(b.sx0 == 0 && b.sx1 == 1280 && b.sy0 == 107 && b.sy1 == 692);
    // a picture wider than the surface
    const PicturePlace wide = place_picture(1576, 720, 1280, 720, F::Crop);
    CHECK(is(wide, 1576, 720, -148, 0));
    b = picture_blit(wide, 1576, 720, 1280, 720);
    CHECK(b.sx0 == 148 && b.sx1 == 1428 && b.sy0 == 0 && b.sy1 == 720 && b.dx0 == 0 && b.dx1 == 1280);
    CHECK(is(place_picture(1576, 720, 1280, 720, F::Fit), 1280, 584, 0, 68));
    // the same shape: every way gives the whole surface
    for (F f : {F::Fit, F::Crop, F::Stretch}) {
        CHECK(is(place_picture(854, 480, 1920, 1080, f), 1920, 1080, 0, 0));
        CHECK(is(place_picture(1280, 720, 1280, 720, f), 1280, 720, 0, 0));
    }
    // any sizes: covered and in proportion; the texels of a blit lie inside the picture and scale the same both ways
    int bad = 0;
    for (uint32_t sw = 300; sw < 2600; sw += 173) {
        for (uint32_t sh = 200; sh < 1500; sh += 97) {
            for (uint32_t dw = 640; dw < 3200; dw += 311) {
                for (uint32_t dh = 360; dh < 1500; dh += 229) {
                    const PicturePlace p = place_picture(sw, sh, dw, dh, F::Crop);
                    const PicturePlace q = place_picture(sw, sh, dw, dh, F::Fit);
                    if (p.w < dw || p.h < dh || p.x > 0 || p.y > 0) ++bad;
                    if (q.w > dw || q.h > dh || q.x < 0 || q.y < 0) ++bad;
                    const double kx = double(p.w) / sw, ky = double(p.h) / sh;
                    if (std::abs(kx / ky - 1.0) > 0.01) ++bad;
                    for (const PicturePlace& r : {p, q}) {
                        const PictureBlit t = picture_blit(r, sw, sh, dw, dh);
                        if (t.sx0 < 0 || t.sy0 < 0 || t.sx1 > int(sw) || t.sy1 > int(sh) || t.sx0 >= t.sx1 || t.sy0 >= t.sy1) ++bad;
                        if (t.dx0 < 0 || t.dy0 < 0 || t.dx1 > int(dw) || t.dy1 > int(dh) || t.dx0 >= t.dx1 || t.dy0 >= t.dy1) ++bad;
                        const double bx = double(t.dx1 - t.dx0) / (t.sx1 - t.sx0), by = double(t.dy1 - t.dy0) / (t.sy1 - t.sy0);
                        if (std::abs(bx / by - 1.0) > 0.03) ++bad;
                    }
                }
            }
        }
    }
    CHECK(bad == 0);
    std::printf("present_fit: %d checks, %d failed\n", g_checks, g_failed);
    return g_failed ? 1 : 0;
}
