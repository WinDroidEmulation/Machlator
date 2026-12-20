#pragma once

// Where the game's picture goes on the surface when the two have different shapes, and which part of it is seen.
// No Vulkan here (tests/test_metal_logic/present_fit_test.cpp).

#include <algorithm>
#include <cstdint>

namespace machlator::gfx::metal {

enum class ScreenFill : int {
    Fit = 0,      // the whole picture, black at the sides
    Crop = 1,     // enlarged in its own proportions until it covers the surface; what sticks out is cut off
    Stretch = 2,  // the whole picture over the whole surface, in the surface's proportions
};

// The picture's rectangle on the surface, w x h at (x, y). With Crop x or y is negative and w or h larger than the surface.
struct PicturePlace {
    uint32_t w = 0, h = 0;
    int32_t x = 0, y = 0;
};

inline PicturePlace place_picture(uint32_t src_w, uint32_t src_h, uint32_t dst_w, uint32_t dst_h, ScreenFill fill) {
    const uint64_t sw = std::max(1u, src_w), sh = std::max(1u, src_h);
    uint32_t w = std::max(1u, dst_w), h = std::max(1u, dst_h);
    const bool taller = sw * h <= sh * w;  // the picture is narrower (taller) than the surface
    if (fill == ScreenFill::Fit) {
        if (taller) {
            w = std::max(1u, static_cast<uint32_t>(sw * h / sh));
        } else {
            h = std::max(1u, static_cast<uint32_t>(sh * w / sw));
        }
    } else if (fill == ScreenFill::Crop) {
        if (taller) {
            h = static_cast<uint32_t>((sh * w + sw / 2) / sw);
        } else {
            w = static_cast<uint32_t>((sw * h + sh / 2) / sh);
        }
    }
    // 854x480 is not exactly 16:9: the fit into 1920x1080 came out as 1920x1079 with a black row (log 204307). A
    // difference of up to two pixels is rounding, not another shape: exactly the surface.
    auto near = [](uint32_t a, uint32_t b) { return (a > b ? a - b : b - a) <= 2; };
    if (near(w, dst_w)) w = dst_w;
    if (near(h, dst_h)) h = dst_h;
    PicturePlace p;
    p.w = w;
    p.h = h;
    p.x = (static_cast<int32_t>(dst_w) - static_cast<int32_t>(w)) / 2;
    p.y = (static_cast<int32_t>(dst_h) - static_cast<int32_t>(h)) / 2;
    return p;
}

// For a blit, whose target has to lie inside the surface: the part of the surface the picture covers and the texels of the
// picture that belong there.
struct PictureBlit {
    int32_t sx0 = 0, sy0 = 0, sx1 = 0, sy1 = 0;
    int32_t dx0 = 0, dy0 = 0, dx1 = 0, dy1 = 0;
};

inline PictureBlit picture_blit(const PicturePlace& p, uint32_t src_w, uint32_t src_h, uint32_t dst_w, uint32_t dst_h) {
    PictureBlit b;
    auto axis = [](int32_t at, uint32_t size, uint32_t src, uint32_t dst, int32_t* s0, int32_t* s1, int32_t* d0, int32_t* d1) {
        const int64_t end = static_cast<int64_t>(at) + size;
        *d0 = std::max(at, 0);
        *d1 = static_cast<int32_t>(std::min<int64_t>(end, dst));
        auto texel = [&](int64_t d) {  // the nearest texel edge to surface position d
            return static_cast<int32_t>((2 * (d - at) * src + size) / (2 * static_cast<int64_t>(size)));
        };
        *s0 = std::clamp<int32_t>(texel(*d0), 0, static_cast<int32_t>(src) - 1);
        *s1 = std::clamp<int32_t>(texel(*d1), *s0 + 1, static_cast<int32_t>(src));
    };
    axis(p.x, std::max(1u, p.w), std::max(1u, src_w), dst_w, &b.sx0, &b.sx1, &b.dx0, &b.dx1);
    axis(p.y, std::max(1u, p.h), std::max(1u, src_h), dst_h, &b.sy0, &b.sy1, &b.dy0, &b.dy1);
    return b;
}

}  // namespace machlator::gfx::metal
