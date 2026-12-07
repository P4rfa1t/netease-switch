#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <initializer_list>

#include <SDL2/SDL_rect.h>

namespace ntv {

inline constexpr int max_cover_side = 1024;

struct CoverStyle {
    int width = 0;
    int height = 0;
    int radius = 0;
    int fade = 0;
};

inline SDL_Rect coverCrop(int width, int height, CoverStyle target) {
    if (width <= 0 || height <= 0 || target.width <= 0 || target.height <= 0) return {};
    const int64_t wide = int64_t{height} * target.width;
    const int64_t tall = int64_t{width} * target.height;
    if (wide < tall) {
        const int crop = std::max(1, static_cast<int>(wide / target.height));
        return {(width - crop) / 2, 0, crop, height};
    }
    const int crop = std::max(1, static_cast<int>(tall / target.width));
    return {0, (height - crop) / 2, width, crop};
}

inline void bakeCover(uint32_t *pixels, CoverStyle style) {
    const auto [width, height, corner, shade] = style;
    const int radius = std::clamp(corner, 0, std::min(width, height) / 2);
    const int fade = std::clamp(shade, 0, height);
    if (!radius && !fade) return;

    for (int y = 0; y < height; ++y) {
        auto *row = pixels + static_cast<size_t>(y) * width;
        if (fade && y >= height - fade) {
            const unsigned dark = 224 * (y - height + fade + 1) / fade;
            for (int x = 0; x < width; ++x) {
                const uint32_t p = row[x];
                const auto mix = [p, dark](int shift, unsigned background) {
                    return ((((p >> shift) & 255U) * (256 - dark) + background * dark) >> 8) << shift;
                };
                row[x] = (p & 0xff000000U) | mix(16, 12) | mix(8, 16) | mix(0, 22);
            }
        }
        const int edge_y = std::min(y, height - 1 - y);
        if (edge_y >= radius) continue;
        for (int x = 0; x < radius; ++x) {
            int coverage = 0;
            for (int dy : {1, 3}) {
                for (int dx : {1, 3}) {
                    const int cx = 4 * (radius - x) - dx;
                    const int cy = 4 * (radius - edge_y) - dy;
                    coverage += cx * cx + cy * cy <= 16 * radius * radius;
                }
            }
            for (int edge_x : {x, width - 1 - x}) {
                auto &p = row[edge_x];
                p = (p & 0x00ffffffU) | (((p >> 24) * coverage / 4) << 24);
            }
        }
    }
}

inline bool clipArtwork(SDL_Rect &rect, SDL_Rect clip, int x_margin = 0, int y_margin = 0) {
    const int left = std::max(rect.x, clip.x - x_margin);
    const int top = std::max(rect.y, clip.y - y_margin);
    const int right = std::min(rect.x + rect.w, clip.x + clip.w + x_margin);
    const int bottom = std::min(rect.y + rect.h, clip.y + clip.h + y_margin);
    rect = {left, top, right - left, bottom - top};
    return right > left && bottom > top;
}

} // namespace ntv
