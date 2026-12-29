/**
 * @file layout-attributes.h
 * @brief Maps XML-friendly layout properties to the embedded Yoga engine.
 */

#ifndef NXR_UI_VIEW_ATTR_LAYOUT_ATTRIBUTES_H
#define NXR_UI_VIEW_ATTR_LAYOUT_ATTRIBUTES_H

#include <yoga/Yoga.h>

#include <cstddef>
#include <span>
#include <string_view>
#include <utility>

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
 * @param node Existing Yoga node, or null to validate without mutation.
 * @param name Case-sensitive layout property name.
 * @param value Entire property token.
 * @return True if recognized and applied.
 */
[[nodiscard]] bool
ApplyLayoutAttribute(YGNodeRef node, std::string_view name, std::string_view value) noexcept;

/**
 * @brief Parse each property once and install the batch only if all writes are valid.
 * @param node Node being processed in the hierarchy.
 * @param attributes Attributes.
 * @param rejected Rejected.
 * @return True if the operation succeeds.
 */
[[nodiscard]] bool ApplyLayoutBatch(
    YGNodeRef                                                      node,
    std::span<const std::pair<std::string_view, std::string_view>> attributes,
    std::size_t*                                                   rejected = nullptr);

/**
 * @brief Expected layout syntax for diagnostics. Empty for unknown properties.
 * @param name Name used for lookup.
 * @return A borrowed view of the layout hint.
 */
[[nodiscard]] std::string_view LayoutHint(std::string_view name) noexcept;

/**
 * @brief Shared diagnostics for direct updates and declarative construction.
 * @param name Attribute name from the layout declaration.
 * @return A borrowed view of the attribute hint.
 */
[[nodiscard]] std::string_view AttributeHint(std::string_view name) noexcept;

}

#endif
