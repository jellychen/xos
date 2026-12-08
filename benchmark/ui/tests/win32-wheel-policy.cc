/**
 * @file win32-wheel-policy.cc
 * @brief Verifies Win32 wheel units without changing the active desktop's settings.
 */

#include "ui/platform/backend/windows/win32-wheel-settings.h"

namespace XOS::UI {

/**
 * @brief Check fractional reports, page conversion, caps and disabled native axes.
 * @return True when Win32 messages retain direction, source and the configured distance.
 */
bool CheckWin32WheelPolicy() {
    using Source = PointerEvent::ScrollSource;
    using Unit   = PointerEvent::ScrollUnit;

    const Detail::Win32WheelSettings custom(4, 5);
    const auto vertical   = custom.Translate(WM_MOUSEWHEEL, MAKEWPARAM(0, -30), 18, 42);
    const auto horizontal = custom.Translate(WM_MOUSEHWHEEL, MAKEWPARAM(0, 120), 18, 42);
    if (!vertical || !horizontal || vertical->scroll_source_ != Source::WHEEL_FRACTION ||
        vertical->scroll_unit_ != Unit::PIXELS || vertical->scroll_y_ != 16 ||
        vertical->scroll_x_ != 0 || vertical->x_ != 18 || vertical->y_ != 42 ||
        horizontal->scroll_source_ != Source::WHEEL || horizontal->scroll_x_ != 80 ||
        horizontal->scroll_y_ != 0) {
        return false;
    }

    const Detail::Win32WheelSettings pages(WHEEL_PAGESCROLL, 0);
    const auto upward = pages.Translate(WM_MOUSEWHEEL, MAKEWPARAM(0, 240), 0, 0);
    const auto half   = pages.Translate(WM_MOUSEWHEEL, MAKEWPARAM(0, -60), 0, 0);
    if (!upward || !half || upward->scroll_unit_ != Unit::PAGES ||
        upward->ResolveScrollDistance(upward->scroll_y_, 80) != -160 ||
        half->ResolveScrollDistance(half->scroll_y_, 240) != 120 ||
        pages.Translate(WM_MOUSEHWHEEL, MAKEWPARAM(0, 120), 0, 0) ||
        pages.Translate(WM_MOUSEWHEEL, 0, 0, 0)) {
        return false;
    }

    const Detail::Win32WheelSettings limited(0, 100);
    const auto left = limited.Translate(WM_MOUSEHWHEEL, MAKEWPARAM(0, -60), 0, 0);
    return left && left->ResolveScrollDistance(left->scroll_x_, 140) == -70 &&
           !limited.Translate(WM_MOUSEWHEEL, MAKEWPARAM(0, 120), 0, 0);
}

}
