/** @file inspection-map.h
 * @brief Normal-space inspection patterns shared by the swatches and the CAD viewport.
 */
#ifndef APP_SR3D_MODEL_SURFACE_INSPECTION_MAP_H
#define APP_SR3D_MODEL_SURFACE_INSPECTION_MAP_H
#include "../sculpt-matcap.h"
#include "components/nerion/core/image.h"
#include <algorithm>
#include <cmath>
#include <numbers>

namespace XOS::Sr3d::Detail {
inline constexpr int kSurfaceMatcaps = int(kMatcaps.size()) + 6;

// These are view-space reflection aids, not measurements of surface curvature.
// Generate only when requested. A small copy supplies the exact same swatch.
inline Nerion::Image InspectionMap(int index, int side) {
    const int mode = index - int(kMatcaps.size());
    if (mode < 0 || index >= kSurfaceMatcaps || side < 1 || side > 1024) {
        return {};
    }
    Nerion::Image image;
    image.size_ = {side, side};
    image.pixels_.resize(size_t(side) * side * 4);
    auto band = [&](float phase) {
        constexpr float tau = 2.f * std::numbers::pi_v<float>;
        return std::clamp(.5f + std::sin(tau * phase) * (side / 96.f), 0.f, 1.f);
    };
    using Color = std::array<int, 3>;
    for (int row = 0; row < side; ++row) {
        float y = (row + .5f) / side;
        for (int col = 0; col < side; ++col) {
            float x = (col + .5f) / side;
            Color color{9, 10, 12};
            if (mode == 1 && y < .5f) {
                color = {135, 79, 232};
            }
            if (mode == 2) {
                const int v = int(132 * band(10 * std::hypot(x - .5f, y - .5f)));
                color       = {108 + v, 122 + v, 210 + v / 3};
            }
            if (mode == 3) {
                color = y < .5f ? Color{31, 214, 108} : Color{235, 49, 58};
            }
            if (mode >= 4) {
                const int v = 21 + int(213 * band(14 * (mode == 4 ? y : x)));
                color       = {v, v, v};
            }
            auto p = image.pixels_.data() + 4 * (row * side + col);
            std::copy(color.begin(), color.end(), p);
            p[3] = 255;
        }
    }
    return image;
}
}
#endif
