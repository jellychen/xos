/**
 * @file viewport.h
 * @brief Reports layout size changes to scripts before the subtree is painted.
 */

#ifndef COMPONENTS_UI_SCRIPTER_VIEWPORT_H
#define COMPONENTS_UI_SCRIPTER_VIEWPORT_H

#include "../view/base/element-group.h"

namespace XOS::UI::Scripter::Detail {

/**
 * @brief A flexible container with a synchronous resize notification in logical units.
 */
class Viewport final : public ElementGroup {
private:

    /**
     * @brief Notify subscribers after child layout, only when the available extent changes.
     */
    void OnLayout() override {
        ElementGroup::OnLayout();

        /*
         * Store the size before invoking application code. A transform or a nested layout
         * requested by the callback must not cause another notification for the same size.
         */
        const auto bounds = GetBounds();
        const auto size   = SkSize::Make(bounds.width(), bounds.height());
        if (size != size_) {
            size_ = size;
            EmitEvent("resize");
        }
    }

    /**
     * @brief Last delivered logical extent, initially empty until the first layout.
     */
    SkSize size_ = SkSize::MakeEmpty();
};

}

#endif
