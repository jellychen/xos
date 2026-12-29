/**
 * @file win32-wheel-settings.cc
 * @brief Reads per-axis native wheel settings and preserves fractional mouse-wheel reports.
 */

#include "win32-wheel-settings.h"

#include <cmath>
#include <windowsx.h>

namespace XOS::UI::Detail {

/**
 * @brief Store the initial wheel policy until the native settings are available.
 * @param lines Vertical lines or WHEEL_PAGESCROLL.
 * @param characters Horizontal characters or WHEEL_PAGESCROLL.
 */
Win32WheelSettings::Win32WheelSettings(UINT lines, UINT characters) noexcept
    : lines_(lines), characters_(characters) {
}

/**
 * @brief Preserve the previous value for an axis when its native query fails.
 */
void Win32WheelSettings::Refresh() noexcept {
    UINT value = 0;
    if (SystemParametersInfoW(SPI_GETWHEELSCROLLLINES, 0, &value, 0)) {
        lines_ = value;
    }
    if (SystemParametersInfoW(SPI_GETWHEELSCROLLCHARS, 0, &value, 0)) {
        characters_ = value;
    }
}

/**
 * @brief Keep the native direction, fractional detents and page policy in the portable event.
 * @param message Vertical or horizontal wheel message.
 * @param parameter Native value containing signed wheel units.
 * @param x Pointer x in logical pixels.
 * @param y Pointer y in logical pixels.
 * @return Scroll event or an empty result when scrolling is disabled for this axis.
 */
std::optional<PointerEvent>
Win32WheelSettings::Translate(UINT message, WPARAM parameter, float x, float y) const noexcept {
    const bool horizontal = message == WM_MOUSEHWHEEL;
    const UINT amount     = horizontal ? characters_ : lines_;
    const auto units      = GET_WHEEL_DELTA_WPARAM(parameter);
    if (amount == 0 || units == 0) {
        return {};
    }
    const float  detents = static_cast<float>(units) / WHEEL_DELTA;
    PointerEvent event{PointerEvent::Type::SCROLL, x, y};
    event.scroll_native_units_ = units;
    event.scroll_source_       = units % WHEEL_DELTA == 0 ? PointerEvent::ScrollSource::WHEEL
                                                          : PointerEvent::ScrollSource::WHEEL_FRACTION;
    const bool pages           = amount == WHEEL_PAGESCROLL;
    if (pages) {
        event.scroll_unit_ = PointerEvent::ScrollUnit::PAGES;
    } else {
        event.scroll_page_limit_ = std::abs(detents);
    }

    /*
     * One nominal line is 16 logical pixels. Three lines keep the default 48-pixel step.
     */
    const float distance = pages ? detents : detents * static_cast<float>(amount) * 16.f;
    if (horizontal) {
        event.scroll_x_ = distance;
    } else {
        event.scroll_y_ = -distance;
    }
    return event;
}

}
