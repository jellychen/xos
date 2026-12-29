/**
 * @file tool-popup-placement.cc
 * @brief Applies desktop menu placement rules after the backend resolves screen coordinates.
 */

#include "tool-popup-placement.h"

#include <algorithm>
#include <cmath>

namespace XOS::UI::Detail {

/**
 * @brief Align with the anchor and prefer the side that can contain the full menu.
 * @param anchor Nonempty anchor in top-down screen coordinates.
 * @param size Desired popup width and height.
 * @param workArea Usable monitor bounds in the same coordinate system.
 * @param alignRight True for right-edge alignment.
 * @param beside True to prefer the right side in LTR or the left side in RTL.
 * @return Fitted popup rectangle, or no placement if the request cannot be displayed.
 */
std::optional<SkRect>
PlaceToolPopup(SkRect anchor, SkSize size, SkRect workArea, bool alignRight, bool beside) noexcept {
    if (!anchor.isFinite() || !workArea.isFinite() || size.isEmpty() ||
        !std::isfinite(size.width()) || !std::isfinite(size.height()) ||
        !SkRect::Intersects(anchor, workArea)) {
        return {};
    }

    if (beside) {
        const auto left      = std::max(0.f, anchor.left() - workArea.left());
        const auto right     = std::max(0.f, workArea.right() - anchor.right());
        const auto preferred = alignRight ? left : right;
        const auto alternate = alignRight ? right : left;
        const bool flip      = (preferred < size.width() && alternate > preferred);
        const bool placeLeft = alignRight != flip;
        const auto width     = std::min(size.width(), placeLeft ? left : right);
        const auto height    = std::min(size.height(), workArea.height());
        if (width <= 0) {
            return {};
        }
        return SkRect::MakeXYWH(
            placeLeft ? anchor.left() - width : anchor.right(),
            std::clamp(anchor.top(), workArea.top(), workArea.bottom() - height),
            width,
            height);
    }

    const auto above  = std::max(0.f, anchor.top() - workArea.top());
    const auto below  = std::max(0.f, workArea.bottom() - anchor.bottom());
    const bool flip   = below < size.height() && above > below;
    const auto height = std::min(size.height(), flip ? above : below);
    if (height <= 0) {
        return {};
    }
    const auto width = std::min(size.width(), workArea.width());
    return SkRect::MakeXYWH(
        std::clamp(
            alignRight ? anchor.right() - width : anchor.left(),
            workArea.left(),
            workArea.right() - width),
        flip ? anchor.top() - height : anchor.bottom(),
        width,
        height);
}

}
