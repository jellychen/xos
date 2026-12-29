/**
 * @file dimension.h
 * @brief Select Yoga setters for pixel, percentage and automatic dimensions.
 */

#ifndef XOS_UI_VIEW_ATTR_DIMENSION_H
#define XOS_UI_VIEW_ATTR_DIMENSION_H

#include <yoga/Yoga.h>
#include <string_view>

namespace XOS::UI::Detail {

/**
 * @brief Defines the point, percentage and automatic variants of a Yoga dimension setter.
 */
struct Dimension {
    /**
     * @brief Declarative attribute name.
     */
    std::string_view name_;

    /**
     * @brief Setter for a value in logical pixels.
     */
    void (*points_)(YGNodeRef, float);

    /**
     * @brief Setter for a percentage of the containing dimension.
     */
    void (*percent_)(YGNodeRef, float);

    /**
     * @brief Optional setter for automatic sizing.
     */
    void (*automatic_)(YGNodeRef);
};

}  // namespace XOS::UI::Detail

#endif  // XOS_UI_VIEW_ATTR_DIMENSION_H
