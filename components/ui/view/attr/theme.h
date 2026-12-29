/**
 * @file theme.h
 * @brief Defines reusable resources and inherited styles for UI views.
 */

#ifndef NXR_UI_VIEW_ATTR_THEME_H
#define NXR_UI_VIEW_ATTR_THEME_H

#include <map>
#include <optional>
#include <string>
#include <string_view>

namespace XOS::UI {

/**
 * @brief Holds declarative style values independent of the XML loader.
 */
class Theme final {
public:

    /**
     * @brief Property map used by style definitions and the builder.
     */
    using Attributes = std::map<std::string, std::string, std::less<>>;

    /**
     * @brief Compare resource and style definitions for a redundant theme switch.
     * @return True when both values compare equal.
     */
    bool operator==(const Theme&) const = default;

    /**
     * @brief Register or replace a resource such as color/accent.
     * @param name Nonempty resource identifier with no leading at-sign.
     * @param value String value or reference to another theme resource.
     */
    void SetResource(std::string name, std::string value);

    /**
     * @brief Register a style used by a component or layout element.
     * @param name Nonempty style name.
     * @param attributes Declarative properties defined by this style.
     * @param parent Optional ancestor style name.
     */
    void SetStyle(std::string name, Attributes attributes, std::string parent = {});

    /**
     * @brief Assign a default style to a registered XML component tag.
     * @param component Case-sensitive component tag.
     * @param style Optional style name. Empty removes a default.
     */
    void SetDefault(std::string component, std::string style);

    /**
     * @brief Collect defaults and named style values with inheritance.
     * @param component Registered XML tag.
     * @param style Optional style name or space-separated sequence in precedence order.
     * @return Merged properties, or no value for unknown or cyclic style references.
     */
    [[nodiscard]] std::optional<Attributes> GetAttributes(
        std::string_view component,
        std::string_view style = {}) const;

    /**
     * @brief Resolve an attribute value through this theme's resource references.
     * @param value Literal or reference in the form @category/name. @@ escapes a literal at-sign.
     * @return Expanded value, or no value for a missing resource or cycle.
     */
    [[nodiscard]] std::optional<std::string> Resolve(std::string_view value) const;

private:

    /**
     * @brief Named attribute set inheriting an optional parent style.
     */
    struct Style {
        /**
         * @brief Compare inherited style definitions and their property values.
         * @return True when both values compare equal.
         */
        bool operator==(const Style&) const = default;

        /**
         * @brief Explicit attributes overriding the inherited style.
         */
        Attributes attributes_;

        /**
         * @brief Name of the style inherited by this one, if present.
         */
        std::string parent_;
    };

    /**
     * @brief Merge the named style and its ancestors into an attribute map.
     * @param name Existing style name, or empty.
     * @param attributes Output properties to override.
     * @return True on successful resolution.
     */
    [[nodiscard]] bool Merge(std::string_view name, Attributes& attributes) const;

    /**
     * @brief Apply a named style or a sequence of styles in declaration order.
     * @param names Style name or space-separated style list.
     * @param attributes Output attributes with later styles taking precedence.
     * @return True if every named style resolves.
     */
    [[nodiscard]] bool MergeStyleList(std::string_view names, Attributes& attributes) const;

    /**
     * @brief Resource values indexed by category and identifier.
     */
    Attributes resources_;

    /**
     * @brief Default style name for each registered component tag.
     */
    Attributes defaults_;

    /**
     * @brief Named style declarations and their inherited style relationships.
     */
    std::map<std::string, Style, std::less<>> styles_;
};

}

#endif
