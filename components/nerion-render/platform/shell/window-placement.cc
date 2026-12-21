/**
 * @file window-placement.cc
 * @brief Fits borderless windows to an output without rounding their last pixel offscreen.
 */

#include "window-placement.h"

#include <algorithm>
#include <cmath>
#include <limits>

namespace XOS::Nerion::Detail {

/**
 * @brief Resolve size first so every alignment has a nonnegative range of valid origins.
 * @param screen Output rectangle in the native desktop coordinate system.
 * @param logical Requested client dimensions in points.
 * @param unitsPerPoint Scaling from logical points to desktop coordinates.
 * @param anchor Optional corner, edge midpoint or center.
 * @param origin Free placement requested in desktop coordinates.
 * @return Logical dimensions and desktop origin for the borderless client.
 */
WindowPlacement FitWindow(
    const DesktopScreen&        screen,
    PixelSize                   logical,
    float                       unitsPerPoint,
    std::optional<WindowAnchor> anchor,
    std::pair<int, int>         origin) noexcept {
    /*
     * Bound size before rounding to the native pixel grid.
     */
    const double scale   = std::isfinite(unitsPerPoint) && unitsPerPoint > 0 ? unitsPerPoint : 1;
    const auto   fitSize = [scale](int requested, int extent) {
        return std::clamp(
            requested, 1, static_cast<int>(std::clamp(std::floor(extent / scale), 1., 16384.)));
    };
    const PixelSize fitted{
        fitSize(logical.width_, screen.width_), fitSize(logical.height_, screen.height_)};

    /*
     * Rows and columns of WindowAnchor are ordered from upper-left to lower-right.
     */
    const auto align = [&](int coordinate, int begin, int extent, int size, int which) {
        const auto room   = std::max<std::int64_t>(0, extent - std::llround(size * scale));
        const auto offset = anchor ? room * which / 2
                                   : std::clamp<std::int64_t>(
                                         static_cast<std::int64_t>(coordinate) - begin, 0, room);
        return static_cast<int>(std::clamp<std::int64_t>(
            begin + offset, std::numeric_limits<int>::min(), std::numeric_limits<int>::max()));
    };
    const auto index = static_cast<int>(anchor.value_or(WindowAnchor::CENTER));
    return {
        fitted,
        {align(origin.first, screen.x_, screen.width_, fitted.width_, index % 3),
          align(origin.second, screen.y_, screen.height_, fitted.height_, index / 3)}
    };
}

}
