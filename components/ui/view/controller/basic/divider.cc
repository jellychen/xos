/**
 * @file divider.cc
 * @brief Provides a themeable separator through the shared view background.
 */

#include "divider.h"

namespace XOS::UI {

/**
 * @brief Initialize a readable neutral separator color.
 */
Divider::Divider() : Element(true, false) {
    SetBackground(SkColorSetRGB(216, 222, 233));
}

/**
 * @brief Change the line orientation and invalidate Yoga's cached measurement.
 * @param name Declarative property name.
 * @param value Horizontal, vertical or inherited property value.
 * @return True when accepted.
 */
bool Divider::SetAttribute(std::string_view name, std::string_view value) {
    if (name == "orientation") {
        if (value != "horizontal" && value != "vertical") {
            return false;
        }
        vertical_ = value == "vertical";
        InvalidateMeasurement();
        return true;
    }
    return Element::SetAttribute(name, value);
}

/**
 * @brief Return the separator's one-pixel intrinsic thickness.
 * @return Logical default extent before cross-axis flex stretching.
 */
SkSize Divider::MeasureContent() const noexcept {
    return vertical_ ? SkSize::Make(1, 0) : SkSize::Make(0, 1);
}

}
