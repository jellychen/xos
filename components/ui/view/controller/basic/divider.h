/**
 * @file divider.h
 * @brief Declares a themed horizontal or vertical separator.
 */

#ifndef NXR_UI_VIEW_CONTROLLER_BASIC_DIVIDER_H
#define NXR_UI_VIEW_CONTROLLER_BASIC_DIVIDER_H

#include "../../base/element.h"

namespace XOS::UI {

/**
 * @brief Supplies a one-logical-pixel separator which can stretch through Yoga.
 */
class Divider final : public Element {
public:

    /**
     * @brief Set the default separator color.
     */
    Divider();

    /**
     * @brief Configure orientation or an inherited background and layout property.
     * @param name Declarative attribute name.
     * @param value Attribute token.
     * @return True for valid values.
     */
    bool SetAttribute(std::string_view name, std::string_view value) override;

private:

    /**
     * @brief Give the separator its intrinsic thickness.
     * @return Default logical separator size.
     */
    [[nodiscard]] SkSize MeasureContent() const noexcept override;

    /**
     * @brief Whether the stroke follows the vertical axis.
     */
    bool vertical_ = false;
};

}

#endif
