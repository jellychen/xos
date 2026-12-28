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
#include <iterator>
#include <map>
#include <optional>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace XOS::UI {

class ViewEvent;
class Element;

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

    using Initializer = std::function<bool(Element&)>;
    std::shared_ptr<const Initializer> initialize_;

    /** Configure each fresh instance after attributes and children, before initial animation. */
    template<class T = Element, class Action>
    LayoutNode& OnCreate(Action&& action) & {
        return AddInitializer([fn = std::forward<Action>(action)](Element& view) mutable {
            auto* typed = dynamic_cast<T*>(&view);
            if (!typed) return false;
            std::invoke(fn, *typed);
            return true;
        });
    }
    template<class T = Element, class Action>
    LayoutNode&& OnCreate(Action&& action) && {
        return std::move(OnCreate<T>(std::forward<Action>(action)));
    }
    LayoutNode& LayerCache(bool enabled = true) & { return Attr("layer-cache", enabled); }
    LayoutNode&& LayerCache(bool enabled = true) && { return std::move(LayerCache(enabled)); }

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
        if (children_.empty()) children_.reserve((std::size_t{0} + ... + ChildCount(children)));
        (AppendChild(std::forward<Nodes>(children)), ...);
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

    template<class Action>
    LayoutNode& OnTextChanged(Action&& action) & {
        return On("text-changed", std::forward<Action>(action));
    }
    template<class Action>
    LayoutNode&& OnTextChanged(Action&& action) && {
        return std::move(OnTextChanged(std::forward<Action>(action)));
    }
    template<class Action>
    LayoutNode& OnCheckedChanged(Action&& action) & {
        return On("checked-changed", std::forward<Action>(action));
    }
    template<class Action>
    LayoutNode&& OnCheckedChanged(Action&& action) && {
        return std::move(OnCheckedChanged(std::forward<Action>(action)));
    }
    template<class Action>
    LayoutNode& OnValueChanged(Action&& action) & {
        return On("value-changed", std::forward<Action>(action));
    }
    template<class Action>
    LayoutNode&& OnValueChanged(Action&& action) && {
        return std::move(OnValueChanged(std::forward<Action>(action)));
    }
    template<class Action>
    LayoutNode& OnSelectionChanged(Action&& action) & {
        return On("selection-changed", std::forward<Action>(action));
    }
    template<class Action>
    LayoutNode&& OnSelectionChanged(Action&& action) && {
        return std::move(OnSelectionChanged(std::forward<Action>(action)));
    }
    LayoutNode& PaddingHorizontal(const auto& value) & { return Attr("padding-horizontal", value); }
    LayoutNode&& PaddingHorizontal(const auto& value) && { return std::move(PaddingHorizontal(value)); }
    LayoutNode& PaddingVertical(const auto& value) & { return Attr("padding-vertical", value); }
    LayoutNode&& PaddingVertical(const auto& value) && { return std::move(PaddingVertical(value)); }
    LayoutNode& Value(float value) & { return Attr("value", value); }
    LayoutNode&& Value(float value) && { return std::move(Value(value)); }
    LayoutNode& SelectedIndex(int value) & { return Attr("selected-index", value); }
    LayoutNode&& SelectedIndex(int value) && { return std::move(SelectedIndex(value)); }
    LayoutNode& Tooltip(std::string_view text) & { return Attr("tooltip", text); }
    LayoutNode&& Tooltip(std::string_view text) && { return std::move(Tooltip(text)); }

    LayoutNode& Id(std::string_view value) & { return Attr("id", value); }
    LayoutNode&& Id(std::string_view value) && { return std::move(Id(value)); }
    LayoutNode& Style(std::string_view value) & { return Attr("style", value); }
    LayoutNode&& Style(std::string_view value) && { return std::move(Style(value)); }
    LayoutNode& Model(std::string_view name) & { return Attr("bind-model", name); }
    LayoutNode&& Model(std::string_view name) && { return std::move(Model(name)); }
    LayoutNode& ItemTemplate(std::string_view name) & { return Attr("item-template", name); }
    LayoutNode&& ItemTemplate(std::string_view name) && { return std::move(ItemTemplate(name)); }
    LayoutNode& Selection(std::string_view name) & { return Attr("bind-selection", name); }
    LayoutNode&& Selection(std::string_view name) && { return std::move(Selection(name)); }
    LayoutNode& Command(std::string_view name) & { return Attr("bind-command", name); }
    LayoutNode&& Command(std::string_view name) && { return std::move(Command(name)); }
    LayoutNode& DragGroup(std::string_view name) & { return Attr("bind-drag", name); }
    LayoutNode&& DragGroup(std::string_view name) && { return std::move(DragGroup(name)); }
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

    LayoutNode& Borderless(bool enabled = true) & { return Attr("borderless", enabled); }
    LayoutNode&& Borderless(bool enabled = true) && { return std::move(Borderless(enabled)); }
    LayoutNode& IconSize(float size) & { return Attr("icon-size", size); }
    LayoutNode&& IconSize(float size) && { return std::move(IconSize(size)); }
    LayoutNode& AutoIconSize() & { return Attr("icon-size", "auto"); }
    LayoutNode&& AutoIconSize() && { return std::move(AutoIconSize()); }
    LayoutNode& IconGap(float gap) & { return Attr("icon-gap", gap); }
    LayoutNode&& IconGap(float gap) && { return std::move(IconGap(gap)); }
    LayoutNode& Icon(std::string_view nameOrFile) &;
    LayoutNode&& Icon(std::string_view nameOrFile) && { return std::move(Icon(nameOrFile)); }
    LayoutNode& Center() & { return Attr("align-items", "center").Attr("justify-content", "center"); }
    LayoutNode&& Center() && { return std::move(Center()); }
    LayoutNode& Transition(std::string_view timing = "desktop") & { return Attr("transition", timing); }
    LayoutNode&& Transition(std::string_view timing = "desktop") && { return std::move(Transition(timing)); }
    LayoutNode& WindowDrag(bool enabled = true) & { return Attr("window-drag", enabled ? "true" : "false"); }
    LayoutNode&& WindowDrag(bool enabled = true) && { return std::move(WindowDrag(enabled)); }
    LayoutNode& InSlot(std::string_view name) & { return Attr("slot", name); }
    LayoutNode&& InSlot(std::string_view name) && { return std::move(InSlot(name)); }

    LayoutNode& Primary() & { return Attr("button-color", "#2563eb").Color("#ffffff"); }
    LayoutNode&& Primary() && { return std::move(Primary()); }

    LayoutNode& AddInitializer(Initializer next);

private:
    static std::size_t ChildCount(const LayoutNode&) { return 1; }
    static std::size_t ChildCount(const std::optional<LayoutNode>& node) { return node.has_value(); }
    static std::size_t ChildCount(const std::vector<LayoutNode>& nodes) { return nodes.size(); }
    void AppendChild(const LayoutNode& node) { children_.push_back(node); }
    void AppendChild(LayoutNode&& node) { children_.push_back(std::move(node)); }
    void AppendChild(std::optional<LayoutNode> node) {
        if (node) children_.push_back(std::move(*node));
    }
    void AppendChild(const std::vector<LayoutNode>& nodes) {
        children_.insert(children_.end(), nodes.begin(), nodes.end());
    }
    void AppendChild(std::vector<LayoutNode>&& nodes) {
        children_.insert(children_.end(), std::make_move_iterator(nodes.begin()),
                         std::make_move_iterator(nodes.end()));
    }
};

}

#endif
