/**
 * @file box-shadow-attributes.h
 * @brief Parses shadow layers provided by the box-shadow attribute.
 */

#ifndef NXR_UI_VIEW_ATTR_BOX_SHADOW_ATTRIBUTES_H
#define NXR_UI_VIEW_ATTR_BOX_SHADOW_ATTRIBUTES_H

#include "common/container/inlined-vector.h"
#include "../../renderer/box-shadow.h"

#include <optional>
#include <string_view>
#include <vector>

namespace XOS::UI::Detail {

/**
 * @brief Read a comma-separated shadow stack or the clearing value none.
 * @param value Borrowed input using logical lengths and color literals.
 * @return Parsed layers in front-to-back order, or no value for an invalid declaration.
 */
[[nodiscard]] std::optional<std::vector<BoxShadow>> ParseBoxShadows(std::string_view value);

/**
 * @brief Retain the common shadow stack inline while assigning a live property.
 * @param value Input text to decode.
 * @return The matching value, or no value if unavailable.
 */
[[nodiscard]] std::optional<Common::SmallVector<BoxShadow, 4>> ParseInlineShadows(
    std::string_view value);

}

#endif
