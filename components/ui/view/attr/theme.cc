/**
 * @file theme.cc
 * @brief Resolves component defaults, style inheritance and resource names.
 */

#include "theme.h"

#include <utility>
#include <vector>

namespace XOS::UI {

/**
 * @brief Store the resolved name independently of existing style data.
 * @param name Resource key without its syntax prefix.
 * @param value Resource value or alias.
 */
void Theme::SetResource(std::string name, std::string value) {
    resources_.insert_or_assign(std::move(name), std::move(value));
}

/**
 * @brief Store a named style and its optional parent.
 * @param name Style key.
 * @param attributes Explicit properties.
 * @param parent Parent style name.
 */
void Theme::SetStyle(std::string name, Attributes attributes, std::string parent) {
    styles_.insert_or_assign(std::move(name), Style{std::move(attributes), std::move(parent)});
}

/**
 * @brief Update the default style for one component.
 * @param component Registered component tag.
 * @param style Named style or empty to remove it.
 */
void Theme::SetDefault(std::string component, std::string style) {
    if (style.empty()) {
        defaults_.erase(component);
    } else {
        defaults_.insert_or_assign(std::move(component), std::move(style));
    }
}

/**
 * @brief Return the component's default style with explicit style values overlaid.
 * @param component Registered tag.
 * @param style Optional named style.
 * @return Merged attributes or no value for broken style links.
 */
std::optional<Theme::Attributes> Theme::GetAttributes(
    std::string_view component,
    std::string_view style) const {
    Attributes attributes;
    if (const auto found = defaults_.find(component);
        found != defaults_.end() && !Merge(found->second, attributes)) {
        return {};
    }
    if (!MergeStyleList(style, attributes)) {
        return {};
    }
    return attributes;
}

/**
 * @brief Overlay multiple named styles after applying component defaults.
 * @param names A style name or a whitespace-separated list.
 * @param attributes Destination properties.
 * @return True when the complete list resolves.
 */
bool Theme::MergeStyleList(std::string_view names, Attributes& attributes) const {
    /*
     * An exact match preserves a legacy style whose name itself contains whitespace.
     */
    if (names.empty() || styles_.contains(names)) {
        return Merge(names, attributes);
    }
    constexpr std::string_view kWhitespace = " \t\r\n";
    bool                       applied     = false;
    while (!names.empty()) {
        const auto first = names.find_first_not_of(kWhitespace);
        if (first == std::string_view::npos) {
            break;
        }
        names.remove_prefix(first);
        const auto name = names.substr(0, names.find_first_of(kWhitespace));
        if (!Merge(name, attributes)) {
            return false;
        }
        names.remove_prefix(name.size());
        applied = true;
    }
    return applied;
}

/**
 * @brief Follow resource aliases with a finite bound on reference chains.
 * @param value Literal string or resource reference.
 * @return Resolved string or no value for missing or cyclic references.
 */
std::optional<std::string> Theme::Resolve(std::string_view value) const {
    for (std::size_t depth = 0; depth <= resources_.size(); ++depth) {
        if (value.starts_with("@@")) {
            return std::string(value.substr(1));
        }
        if (!value.starts_with('@')) {
            return std::string(value);
        }
        const auto found = resources_.find(value.substr(1));
        if (found == resources_.end()) {
            return {};
        }
        value = found->second;
    }
    return {};
}

/**
 * @brief Walk the style ancestry, then apply less specific properties first.
 * @param name Style name or empty.
 * @param attributes Output map for merged properties.
 * @return True if the parent chain terminates.
 */
bool Theme::Merge(std::string_view name, Attributes& attributes) const {
    std::vector<const Style*> path;
    while (!name.empty()) {
        const auto style = styles_.find(name);
        if (style == styles_.end() || path.size() >= styles_.size()) {
            return false;
        }
        path.push_back(&style->second);
        name = style->second.parent_;
    }
    for (auto it = path.rbegin(); it != path.rend(); ++it) {
        for (const auto& [key, value] : (*it)->attributes_) {
            attributes.insert_or_assign(key, value);
        }
    }
    return true;
}

}
