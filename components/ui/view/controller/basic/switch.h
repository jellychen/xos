/**
 * @file switch.h
 * @brief Declares a toggle switch with checkbox value semantics.
 */

#ifndef NXR_UI_VIEW_CONTROLLER_BASIC_SWITCH_H
#define NXR_UI_VIEW_CONTROLLER_BASIC_SWITCH_H

#include "check-box.h"

namespace XOS::UI {

/**
 * @brief Displays the checked state as a sliding on/off indicator.
 */
class Switch final : public CheckBox {
public:

    /**
     * @brief Create an off switch with an optional caption.
     * @param text UTF-8 caption.
     */
    explicit Switch(std::string_view text = {});

private:

    /**
     * @brief Draw the switch track and position its circular thumb.
     * @param canvas Borrowed local canvas.
     * @param bounds Logical indicator area.
     */
    void DrawIndicator(SkCanvas& canvas, const SkRect& bounds) const override;
};

}

#endif
