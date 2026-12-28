/**
 * @file m.cc
 * @brief Resolve the assistant against the current tab and the visible viewport.
 */

#include "m.h"
#include "../base/metrics.h"

#include <algorithm>
#include <cmath>

namespace XOS::Sr3d::Detail {

/**
 * @brief Apply a presentation request while retaining the last expanded placement.
 * @param action Requested change of placement or visibility.
 */
void AssistantModel::Change(AssistantAction action) noexcept {
    using Action = AssistantAction;
    if (action == Action::CLOSE ||
        (action == Action::TOGGLE && open_ && mode_ != Mode::COLLAPSED)) {
        open_ = false;
        mode_ = restore_;
        return;
    }
    if (action == Action::DOCK || action == Action::FLOAT) {
        restore_ = action == Action::DOCK ? Mode::DOCKED : Mode::FLOATING;
    }
    open_ = true;
    mode_ = action == Action::COLLAPSE ? Mode::COLLAPSED : restore_;
}

/**
 * @brief Compute additional space required after the inspector.
 * @param width Available client width in logical points.
 * @return Width including the gutter, zero outside the dock.
 */
float AssistantModel::Reserved(float width) const noexcept {
    if (!open_ || mode_ != Mode::DOCKED) {
        return 0;
    }

    /*
     * At the minimum window width leave the full projection toolbar accessible.
     */
    return std::clamp(std::round(width * .23f), 248.f, 388.f) + kPanelGap;
}

/**
 * @brief Fit the panel or launcher into its available area.
 * @param size Native client dimensions in logical points.
 * @param canvas Visible viewport in client coordinates.
 * @return Client rectangle in logical points, empty when hidden.
 */
SkRect AssistantModel::Bounds(SkSize size, SkRect canvas) const noexcept {
    if (!open_ || size.isEmpty()) {
        return SkRect::MakeEmpty();
    }
    if (mode_ == Mode::DOCKED) {
        const float reserved = Reserved(size.width());
        return SkRect::MakeLTRB(
            size.width() - reserved,
            kTitleHeight,
            size.width() - kPanelGap,
            size.height() - kStatusHeight);
    }
    if (canvas.isEmpty()) {
        return SkRect::MakeEmpty();
    }
    canvas.inset(kCanvasInset, kCanvasInset);
    if (mode_ == Mode::COLLAPSED) {
        const float top = std::min(canvas.top() + kGizmoSize + 8, canvas.bottom() - 36);
        return SkRect::MakeXYWH(canvas.right() - 166, top, 166, 36);
    }

    /*
     * Keep the navigation bar usable. Clear the gizmo when enough height is available.
     */
    const float width  = std::min(348.f, std::max(1.f, canvas.width() - 48));
    const float bottom = canvas.bottom() - kToolbarHeight - 10;
    const float height = std::min(508.f, std::max(1.f, bottom - canvas.top()));
    const float right  = canvas.right() - width;
    const float base   = bottom - height;
    const auto  start  = origin_.value_or(SkPoint::Make(right, base));
    return SkRect::MakeXYWH(
        std::clamp(start.x(), canvas.left(), right),
        std::clamp(start.y(), canvas.top(), std::max(canvas.top(), base)),
        width,
        height);
}

}
