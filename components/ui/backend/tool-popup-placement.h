/**
 * @file tool-popup-placement.h
 * @brief Describes a native auxiliary window aligned with a control.
 */

#ifndef NXR_UI_BACKEND_TOOL_POPUP_PLACEMENT_H
#define NXR_UI_BACKEND_TOOL_POPUP_PLACEMENT_H

#include "include/core/SkRect.h"
#include "include/core/SkSize.h"

#include <optional>

namespace XOS::UI {

/**
 * @brief Positions a nonactivating tool popup relative to its owner's client area.
 */
struct ToolPopupPlacement {
    /**
     * @brief Visible anchor in the owner's top-down logical client coordinates.
     */
    SkRect anchor_;

    /**
     * @brief Preferred positive popup extent in logical pixels.
     */
    SkSize size_;

    /**
     * @brief Align the right rather than left edge when placement permits it.
     */
    bool align_right_ = false;

    /**
     * @brief Place a child menu beside its row instead of below its owner.
     */
    bool beside_ = false;
};

namespace Detail {

/**
 * @brief Fit the preferred popup beside its anchor inside a screen work area.
 * @param anchor Nonempty anchor rectangle in screen coordinates.
 * @param size Preferred extent in the same units as the screen coordinates.
 * @param workArea Usable screen rectangle with a downward-pointing vertical axis.
 * @param alignRight True to align the popup with the anchor's right edge.
 * @param beside True to place a cascading submenu on a horizontal edge.
 * @return Placed rectangle or no value when the anchor is invisible or no space remains.
 */
[[nodiscard]] std::optional<SkRect> PlaceToolPopup(
    SkRect anchor,
    SkSize size,
    SkRect workArea,
    bool   alignRight,
    bool   beside = false) noexcept;

}
}

#endif
