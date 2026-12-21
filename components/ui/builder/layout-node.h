/**
 * @file layout-node.h
 * @brief Shared declarative input for programmatic layouts and decoded XML.
 */
#ifndef NXR_UI_BUILDER_LAYOUT_NODE_H
#define NXR_UI_BUILDER_LAYOUT_NODE_H

#include <charconv>
#include <concepts>
#include <cstddef>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace XOS::UI {

class ViewEvent;

using LayoutAction = std::function<void(ViewEvent&)>;
using LayoutActions = std::map<std::string, LayoutAction, std::less<>>;

/** An owned, reusable description. No Yoga nodes or native resources until build. */
struct LayoutNode {
    std::string name_;
    std::map<std::string, std::string, std::less<>> attributes_;
    std::vector<LayoutNode> children_;
    std::size_t line_ = 0; // One-based for XML, zero for code.

    // Only allocated for inline C++ callbacks. Named actions need no per-node table.
    std::shared_ptr<const LayoutActions> callbacks_;

    LayoutNode& Attr(std::string_view name, std::string_view value) &;
    LayoutNode&& Attr(std::string_view name, std::string_view value) && {
        return std::move(Attr(name, value));
    }
    LayoutNode& Attr(std::string_view name, float value) &;
    LayoutNode&& Attr(std::string_view name, float value) && {
        return std::move(Attr(name, value));
    }

    template<std::integral T>
    LayoutNode& Attr(std::string_view name, T value) & {
        if constexpr (std::same_as<T, bool>) {
            return Attr(name, value ? "true" : "false");
        } else {
            char buffer[32];
            const auto result = std::to_chars(buffer, buffer + sizeof(buffer), value);
            return Attr(name, std::string_view(buffer, result.ptr - buffer));
        }
    }
    template<std::integral T>
    LayoutNode&& Attr(std::string_view name, T value) && {
        return std::move(Attr(name, value));
    }

    /** Move temporary subtrees. A named subtree can be copied into multiple layouts. */
    template<class... Nodes>
    LayoutNode& Children(Nodes&&... children) & {
        if (children_.empty()) children_.reserve(sizeof...(children));
        (children_.emplace_back(std::forward<Nodes>(children)), ...);
        return *this;
    }
    template<class... Nodes>
    LayoutNode&& Children(Nodes&&... children) && {
        return std::move(Children(std::forward<Nodes>(children)...));
    }

    LayoutNode& On(std::string_view event, std::string_view action) &;
    LayoutNode& On(std::string_view event, LayoutAction handler) &;
    LayoutNode& On(std::string_view event, std::function<void()> handler) &;
    template<class Action>
    LayoutNode&& On(std::string_view event, Action&& action) && {
        return std::move(On(event, std::forward<Action>(action)));
    }
    template<class Action>
    LayoutNode& OnClick(Action&& action) & {
        return On("click", std::forward<Action>(action));
    }
    template<class Action>
    LayoutNode&& OnClick(Action&& action) && {
        return std::move(OnClick(std::forward<Action>(action)));
    }

    LayoutNode& Id(std::string_view value) & { return Attr("id", value); }
    LayoutNode&& Id(std::string_view value) && { return std::move(Id(value)); }
    LayoutNode& Style(std::string_view value) & { return Attr("style", value); }
    LayoutNode&& Style(std::string_view value) && { return std::move(Style(value)); }
    LayoutNode& Controller(std::string_view value) & { return Attr("bind-controller", value); }
    LayoutNode&& Controller(std::string_view value) && { return std::move(Controller(value)); }
    LayoutNode& Background(std::string_view value) & { return Attr("background", value); }
    LayoutNode&& Background(std::string_view value) && { return std::move(Background(value)); }
    LayoutNode& Color(std::string_view value) & { return Attr("text-color", value); }
    LayoutNode&& Color(std::string_view value) && { return std::move(Color(value)); }
    LayoutNode& Placeholder(std::string_view value) & { return Attr("placeholder", value); }
    LayoutNode&& Placeholder(std::string_view value) && { return std::move(Placeholder(value)); }
    LayoutNode& Width(const auto& value) & { return Attr("width", value); }
    LayoutNode&& Width(const auto& value) && { return std::move(Width(value)); }
    LayoutNode& Height(const auto& value) & { return Attr("height", value); }
    LayoutNode&& Height(const auto& value) && { return std::move(Height(value)); }
    LayoutNode& Padding(const auto& value) & { return Attr("padding", value); }
    LayoutNode&& Padding(const auto& value) && { return std::move(Padding(value)); }
    LayoutNode& Margin(const auto& value) & { return Attr("margin", value); }
    LayoutNode&& Margin(const auto& value) && { return std::move(Margin(value)); }
    LayoutNode& Gap(const auto& value) & { return Attr("gap", value); }
    LayoutNode&& Gap(const auto& value) && { return std::move(Gap(value)); }
    LayoutNode& Grow(float value) & { return Attr("flex-grow", value); }
    LayoutNode&& Grow(float value) && { return std::move(Grow(value)); }
    LayoutNode& Radius(float value) & { return Attr("corner-radius", value); }
    LayoutNode&& Radius(float value) && { return std::move(Radius(value)); }
    /** Corner radii clockwise from top left, matching Figma rectangleCornerRadii. */
    LayoutNode& Radius(float topLeft, float topRight, float bottomRight, float bottomLeft) &;
    LayoutNode&& Radius(float topLeft, float topRight, float bottomRight, float bottomLeft) && {
        return std::move(Radius(topLeft, topRight, bottomRight, bottomLeft));
    }
    LayoutNode& Animate(std::string_view value) & { return Attr("animate", value); }
    LayoutNode&& Animate(std::string_view value) && { return std::move(Animate(value)); }
    LayoutNode& Opacity(float value) & { return Attr("opacity", value); }
    LayoutNode&& Opacity(float value) && { return std::move(Opacity(value)); }
    LayoutNode& FontSize(float value) & { return Attr("font-size", value); }
    LayoutNode&& FontSize(float value) && { return std::move(FontSize(value)); }
    LayoutNode& Checked(bool value) & { return Attr("checked", value ? "true" : "false"); }
    LayoutNode&& Checked(bool value) && { return std::move(Checked(value)); }
    LayoutNode& Enabled(bool value) & { return Attr("enabled", value ? "true" : "false"); }
    LayoutNode&& Enabled(bool value) && { return std::move(Enabled(value)); }
    LayoutNode& Visible(bool value) & { return Attr("visible", value ? "true" : "false"); }
    LayoutNode&& Visible(bool value) && { return std::move(Visible(value)); }

    LayoutNode& Primary() & { return Attr("button-color", "#2563eb").Color("#ffffff"); }
    LayoutNode&& Primary() && { return std::move(Primary()); }
};

}

#endif
