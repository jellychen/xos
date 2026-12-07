/**
 * @file layout-attributes.h
 * @brief Maps XML-friendly layout properties to the embedded Yoga engine.
 */

#ifndef NXR_UI_VIEW_ATTR_LAYOUT_ATTRIBUTES_H
#define NXR_UI_VIEW_ATTR_LAYOUT_ATTRIBUTES_H

#include <yoga/Yoga.h>

#include <string_view>

namespace XOS::UI::Detail {

/**
 * @brief Validate both axis tokens before applying a size to Yoga.
 * @param node Existing Yoga node.
 * @param width Width in logical pixels, percentage or auto.
 * @param height Height in logical pixels, percentage or auto.
 * @return True when both tokens were accepted.
 */
[[nodiscard]] bool
ApplyLayoutSize(YGNodeRef node, std::string_view width, std::string_view height) noexcept;

/**
 * @brief Parse and apply one named Yoga layout property.
 * @param node Existing Yoga node whose style may be changed.
 * @param name Case-sensitive layout property name.
 * @param value Entire property token.
 * @return True if recognized and applied.
 */
[[nodiscard]] bool
ApplyLayoutAttribute(YGNodeRef node, std::string_view name, std::string_view value) noexcept;

}

#endif
