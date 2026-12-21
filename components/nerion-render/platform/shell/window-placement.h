/**
 * @file window-placement.h
 * @brief Resolves logical window size and position inside an individual display.
 */

#ifndef NXR_RENDER_PLATFORM_SHELL_WINDOW_PLACEMENT_H
#define NXR_RENDER_PLATFORM_SHELL_WINDOW_PLACEMENT_H

#include "screen.h"
#include "window-anchor.h"
#include "../../core/pixel-size.h"

#include <optional>
#include <utility>

namespace XOS::Nerion::Detail {

/**
 * @brief A clamped client size in logical units and top-left origin in desktop units.
 */
struct WindowPlacement {
    /**
     * @brief Client size accepted by the native window setter.
     */
    PixelSize logical_;

    /**
     * @brief Top-left desktop origin after both axes have been constrained.
     */
    std::pair<int, int> origin_;
};

/**
 * @brief Fit the whole window inside a target, including negative monitor origins and mixed DPI.
 * @param screen Output bounds in desktop units.
 * @param logical Requested logical client dimensions.
 * @param unitsPerPoint Desktop units occupied by one logical point on this output.
 * @param anchor Optional persistent alignment on the target.
 * @param origin Requested top-left when no anchor is active.
 * @return Fitted dimensions and a top-left point that keeps all four edges within the output.
 */
[[nodiscard]] WindowPlacement FitWindow(
    const DesktopScreen&        screen,
    PixelSize                   logical,
    float                       unitsPerPoint,
    std::optional<WindowAnchor> anchor,
    std::pair<int, int>         origin) noexcept;

}

#endif
