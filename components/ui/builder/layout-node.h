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

using LayoutAction  = std::function<void(ViewEvent&)>;
using LayoutActions = std::map<std::string, LayoutAction, std::less<>>;

/**
 * @brief An owned, reusable description. No Yoga nodes or native resources until build.
 */
struct LayoutNode {
    /**
     * @brief Factory tag copied from XML or a C++ control declaration.
     */
    std::string name_;

    /**
     * @brief Property names and owned string values applied during construction.
     */
    std::map<std::string, std::string, std::less<>> attributes_;

    /**
     * @brief Ordered child declarations expanded before the parent initializer runs.
     */
    std::vector<LayoutNode> children_;

    /**
     * @brief One-based XML line for diagnostics, or zero for C++ declarations.
     */
    std::size_t line_ = 0;

    /**
     * @brief Inline handlers shared between declaration copies. Named actions require no local
     * table.
     */
    std::shared_ptr<const LayoutActions> callbacks_;

    using Initializer = std::function<bool(Element&)>;

    /**
     * @brief Optional post-build callback invoked on each fresh element before its initial
     * animation.
     */
    std::shared_ptr<const Initializer> initialize_;

    /**
     * @brief Configure each fresh instance after attributes and children, before initial animation.
     * @param action Handler retained by the declaration for each built element.
     * @return This declaration for chained calls.
     */
    template <class T = Element, class Action>
    LayoutNode& OnCreate(Action&& action) & {
        return AddInitializer([fn = std::forward<Action>(action)](Element& view) mutable {
            auto* typed = dynamic_cast<T*>(&view);
            if (!typed) {
                return false;
            }
            std::invoke(fn, *typed);
            return true;
        });
    }

    /**
     * @brief Configure each fresh instance after attributes and children, before initial animation.
     * @param action Handler retained by the declaration for each built element.
     * @return This declaration for chained calls.
     */
    template <class T = Element, class Action>
    LayoutNode&& OnCreate(Action&& action) && {
        return std::move(OnCreate<T>(std::forward<Action>(action)));
    }

    /**
     * @brief Configure the retained drawing policy for this element.
     * @param enabled Retained drawing policy to apply.
     * @return This declaration for chained calls.
     */
    LayoutNode& LayerCache(bool enabled = true) & {
        return Attr("layer-cache", enabled);
    }

    /**
     * @brief Configure the retained drawing policy for this element.
     * @param enabled Retained drawing policy to apply.
     * @return This declaration for chained calls.
     */
    LayoutNode&& LayerCache(bool enabled = true) && {
        return std::move(LayerCache(enabled));
    }

    /**
     * @brief Configure the declarative attribute for this element.
     * @param name Property name stored in the declaration.
     * @param value New property value.
     * @return This declaration for chained calls.
     */
    LayoutNode& Attr(std::string_view name, std::string_view value) &;

    /**
     * @brief Configure the declarative attribute for this element.
     * @param name Property name stored in the declaration.
     * @param value New property value.
     * @return This declaration for chained calls.
     */
    LayoutNode&& Attr(std::string_view name, std::string_view value) && {
        return std::move(Attr(name, value));
    }

    /**
     * @brief Configure the declarative attribute for this element.
     * @param name Property name stored in the declaration.
     * @param value New property value.
     * @return This declaration for chained calls.
     */
    LayoutNode& Attr(std::string_view name, float value) &;

    /**
     * @brief Configure the declarative attribute for this element.
     * @param name Property name stored in the declaration.
     * @param value New property value.
     * @return This declaration for chained calls.
     */
    LayoutNode&& Attr(std::string_view name, float value) && {
        return std::move(Attr(name, value));
    }

    /**
     * @brief Configure the declarative attribute for this element.
     * @param name Property name stored in the declaration.
     * @param value New property value.
     * @return This declaration for chained calls.
     */
    template <std::integral T>
    LayoutNode& Attr(std::string_view name, T value) & {
        if constexpr (std::same_as<T, bool>) {
            return Attr(name, value ? "true" : "false");
        } else {
            char       buffer[32];
            const auto result = std::to_chars(buffer, buffer + sizeof(buffer), value);
            return Attr(name, std::string_view(buffer, result.ptr - buffer));
        }
    }

    /**
     * @brief Configure the declarative attribute for this element.
     * @param name Property name stored in the declaration.
     * @param value New property value.
     * @return This declaration for chained calls.
     */
    template <std::integral T>
    LayoutNode&& Attr(std::string_view name, T value) && {
        return std::move(Attr(name, value));
    }

    /**
     * @brief Move temporary subtrees. A named subtree can be copied into multiple layouts.
     * @return This declaration for chained calls.
     */
    template <class... Nodes>
    LayoutNode& Children(Nodes&&... children) & {
        if (children_.empty()) {
            children_.reserve((std::size_t{0} + ... + ChildCount(children)));
        }
        (AppendChild(std::forward<Nodes>(children)), ...);
        return *this;
    }

    /**
     * @brief Move temporary subtrees. A named subtree can be copied into multiple layouts.
     * @return This declaration for chained calls.
     */
    template <class... Nodes>
    LayoutNode&& Children(Nodes&&... children) && {
        return std::move(Children(std::forward<Nodes>(children)...));
    }

    /**
     * @brief Configure the event handler for this element.
     * @param event Input or control event being dispatched.
     * @param action Handler retained by the declaration for each built element.
     * @return This declaration for chained calls.
     */
    LayoutNode& On(std::string_view event, std::string_view action) &;

    /**
     * @brief Configure the event handler for this element.
     * @param event Input or control event being dispatched.
     * @param handler Callback to register for the requested operation.
     * @return This declaration for chained calls.
     */
    LayoutNode& On(std::string_view event, LayoutAction handler) &;

    /**
     * @brief Configure the event handler for this element.
     * @param event Input or control event being dispatched.
     * @param handler Callback to register for the requested operation.
     * @return This declaration for chained calls.
     */
    LayoutNode& On(std::string_view event, std::function<void()> handler) &;

    /**
     * @brief Configure the event handler for this element.
     * @param event Input or control event being dispatched.
     * @param action Handler retained by the declaration for each built element.
     * @return This declaration for chained calls.
     */
    template <class Action>
    LayoutNode&& On(std::string_view event, Action&& action) && {
        return std::move(On(event, std::forward<Action>(action)));
    }

    /**
     * @brief Configure the activation handler for this element.
     * @param action Handler retained by the declaration for each built element.
     * @return This declaration for chained calls.
     */
    template <class Action>
    LayoutNode& OnClick(Action&& action) & {
        return On("click", std::forward<Action>(action));
    }

    /**
     * @brief Configure the activation handler for this element.
     * @param action Handler retained by the declaration for each built element.
     * @return This declaration for chained calls.
     */
    template <class Action>
    LayoutNode&& OnClick(Action&& action) && {
        return std::move(OnClick(std::forward<Action>(action)));
    }

    /**
     * @brief Configure the text change handler for this element.
     * @param action Handler retained by the declaration for each built element.
     * @return This declaration for chained calls.
     */
    template <class Action>
    LayoutNode& OnTextChanged(Action&& action) & {
        return On("text-changed", std::forward<Action>(action));
    }

    /**
     * @brief Configure the text change handler for this element.
     * @param action Handler retained by the declaration for each built element.
     * @return This declaration for chained calls.
     */
    template <class Action>
    LayoutNode&& OnTextChanged(Action&& action) && {
        return std::move(OnTextChanged(std::forward<Action>(action)));
    }

    /**
     * @brief Configure the checked-state handler for this element.
     * @param action Handler retained by the declaration for each built element.
     * @return This declaration for chained calls.
     */
    template <class Action>
    LayoutNode& OnCheckedChanged(Action&& action) & {
        return On("checked-changed", std::forward<Action>(action));
    }

    /**
     * @brief Configure the checked-state handler for this element.
     * @param action Handler retained by the declaration for each built element.
     * @return This declaration for chained calls.
     */
    template <class Action>
    LayoutNode&& OnCheckedChanged(Action&& action) && {
        return std::move(OnCheckedChanged(std::forward<Action>(action)));
    }

    /**
     * @brief Configure the value change handler for this element.
     * @param action Handler retained by the declaration for each built element.
     * @return This declaration for chained calls.
     */
    template <class Action>
    LayoutNode& OnValueChanged(Action&& action) & {
        return On("value-changed", std::forward<Action>(action));
    }

    /**
     * @brief Configure the value change handler for this element.
     * @param action Handler retained by the declaration for each built element.
     * @return This declaration for chained calls.
     */
    template <class Action>
    LayoutNode&& OnValueChanged(Action&& action) && {
        return std::move(OnValueChanged(std::forward<Action>(action)));
    }

    /**
     * @brief Configure the selection handler for this element.
     * @param action Handler retained by the declaration for each built element.
     * @return This declaration for chained calls.
     */
    template <class Action>
    LayoutNode& OnSelectionChanged(Action&& action) & {
        return On("selection-changed", std::forward<Action>(action));
    }

    /**
     * @brief Configure the selection handler for this element.
     * @param action Handler retained by the declaration for each built element.
     * @return This declaration for chained calls.
     */
    template <class Action>
    LayoutNode&& OnSelectionChanged(Action&& action) && {
        return std::move(OnSelectionChanged(std::forward<Action>(action)));
    }

    /**
     * @brief Configure the left and right padding for this element.
     * @param value Left and right padding to apply.
     * @return This declaration for chained calls.
     */
    LayoutNode& PaddingHorizontal(const auto& value) & {
        return Attr("padding-horizontal", value);
    }

    /**
     * @brief Configure the left and right padding for this element.
     * @param value Left and right padding to apply.
     * @return This declaration for chained calls.
     */
    LayoutNode&& PaddingHorizontal(const auto& value) && {
        return std::move(PaddingHorizontal(value));
    }

    /**
     * @brief Configure the top and bottom padding for this element.
     * @param value Top and bottom padding to apply.
     * @return This declaration for chained calls.
     */
    LayoutNode& PaddingVertical(const auto& value) & {
        return Attr("padding-vertical", value);
    }

    /**
     * @brief Configure the top and bottom padding for this element.
     * @param value Top and bottom padding to apply.
     * @return This declaration for chained calls.
     */
    LayoutNode&& PaddingVertical(const auto& value) && {
        return std::move(PaddingVertical(value));
    }

    /**
     * @brief Configure the initial control value for this element.
     * @param value Initial control value to apply.
     * @return This declaration for chained calls.
     */
    LayoutNode& Value(float value) & {
        return Attr("value", value);
    }

    /**
     * @brief Configure the initial control value for this element.
     * @param value Initial control value to apply.
     * @return This declaration for chained calls.
     */
    LayoutNode&& Value(float value) && {
        return std::move(Value(value));
    }

    /**
     * @brief Configure the initially selected item index for this element.
     * @param value Initially selected item index to apply.
     * @return This declaration for chained calls.
     */
    LayoutNode& SelectedIndex(int value) & {
        return Attr("selected-index", value);
    }

    /**
     * @brief Configure the initially selected item index for this element.
     * @param value Initially selected item index to apply.
     * @return This declaration for chained calls.
     */
    LayoutNode&& SelectedIndex(int value) && {
        return std::move(SelectedIndex(value));
    }

    /**
     * @brief Configure the hover description for this element.
     * @param text Text supplied by the caller.
     * @return This declaration for chained calls.
     */
    LayoutNode& Tooltip(std::string_view text) & {
        return Attr("tooltip", text);
    }

    /**
     * @brief Configure the hover description for this element.
     * @param text Text supplied by the caller.
     * @return This declaration for chained calls.
     */
    LayoutNode&& Tooltip(std::string_view text) && {
        return std::move(Tooltip(text));
    }

    /**
     * @brief Configure the element identifier for this element.
     * @param value Element identifier to apply.
     * @return This declaration for chained calls.
     */
    LayoutNode& Id(std::string_view value) & {
        return Attr("id", value);
    }

    /**
     * @brief Configure the element identifier for this element.
     * @param value Element identifier to apply.
     * @return This declaration for chained calls.
     */
    LayoutNode&& Id(std::string_view value) && {
        return std::move(Id(value));
    }

    /**
     * @brief Configure the named style reference for this element.
     * @param value Named style reference to apply.
     * @return This declaration for chained calls.
     */
    LayoutNode& Style(std::string_view value) & {
        return Attr("style", value);
    }

    /**
     * @brief Configure the named style reference for this element.
     * @param value Named style reference to apply.
     * @return This declaration for chained calls.
     */
    LayoutNode&& Style(std::string_view value) && {
        return std::move(Style(value));
    }

    /**
     * @brief Configure the named data model for this element.
     * @param name Named data model to apply.
     * @return This declaration for chained calls.
     */
    LayoutNode& Model(std::string_view name) & {
        return Attr("bind-model", name);
    }

    /**
     * @brief Configure the named data model for this element.
     * @param name Named data model to apply.
     * @return This declaration for chained calls.
     */
    LayoutNode&& Model(std::string_view name) && {
        return std::move(Model(name));
    }

    /**
     * @brief Configure the reusable item template for this element.
     * @param name Reusable item template to apply.
     * @return This declaration for chained calls.
     */
    LayoutNode& ItemTemplate(std::string_view name) & {
        return Attr("item-template", name);
    }

    /**
     * @brief Configure the reusable item template for this element.
     * @param name Reusable item template to apply.
     * @return This declaration for chained calls.
     */
    LayoutNode&& ItemTemplate(std::string_view name) && {
        return std::move(ItemTemplate(name));
    }

    /**
     * @brief Configure the named selection model for this element.
     * @param name Named selection model to apply.
     * @return This declaration for chained calls.
     */
    LayoutNode& Selection(std::string_view name) & {
        return Attr("bind-selection", name);
    }

    /**
     * @brief Configure the named selection model for this element.
     * @param name Named selection model to apply.
     * @return This declaration for chained calls.
     */
    LayoutNode&& Selection(std::string_view name) && {
        return std::move(Selection(name));
    }

    /**
     * @brief Configure the named action for this element.
     * @param name Named action to apply.
     * @return This declaration for chained calls.
     */
    LayoutNode& Command(std::string_view name) & {
        return Attr("bind-command", name);
    }

    /**
     * @brief Configure the named action for this element.
     * @param name Named action to apply.
     * @return This declaration for chained calls.
     */
    LayoutNode&& Command(std::string_view name) && {
        return std::move(Command(name));
    }

    /**
     * @brief Configure the named drag session for this element.
     * @param name Named drag session to apply.
     * @return This declaration for chained calls.
     */
    LayoutNode& DragGroup(std::string_view name) & {
        return Attr("bind-drag", name);
    }

    /**
     * @brief Configure the named drag session for this element.
     * @param name Named drag session to apply.
     * @return This declaration for chained calls.
     */
    LayoutNode&& DragGroup(std::string_view name) && {
        return std::move(DragGroup(name));
    }

    /**
     * @brief Configure the controller binding for this element.
     * @param value Controller binding to apply.
     * @return This declaration for chained calls.
     */
    LayoutNode& Controller(std::string_view value) & {
        return Attr("bind-controller", value);
    }

    /**
     * @brief Configure the controller binding for this element.
     * @param value Controller binding to apply.
     * @return This declaration for chained calls.
     */
    LayoutNode&& Controller(std::string_view value) && {
        return std::move(Controller(value));
    }

    /**
     * @brief Configure the background paint for this element.
     * @param value Background paint to apply.
     * @return This declaration for chained calls.
     */
    LayoutNode& Background(std::string_view value) & {
        return Attr("background", value);
    }

    /**
     * @brief Configure the background paint for this element.
     * @param value Background paint to apply.
     * @return This declaration for chained calls.
     */
    LayoutNode&& Background(std::string_view value) && {
        return std::move(Background(value));
    }

    /**
     * @brief Configure the foreground color for this element.
     * @param value Foreground color to apply.
     * @return This declaration for chained calls.
     */
    LayoutNode& Color(std::string_view value) & {
        return Attr("text-color", value);
    }

    /**
     * @brief Configure the foreground color for this element.
     * @param value Foreground color to apply.
     * @return This declaration for chained calls.
     */
    LayoutNode&& Color(std::string_view value) && {
        return std::move(Color(value));
    }

    /**
     * @brief Configure the prompt shown when the input is empty for this element.
     * @param value Prompt shown when the input is empty to apply.
     * @return This declaration for chained calls.
     */
    LayoutNode& Placeholder(std::string_view value) & {
        return Attr("placeholder", value);
    }

    /**
     * @brief Configure the prompt shown when the input is empty for this element.
     * @param value Prompt shown when the input is empty to apply.
     * @return This declaration for chained calls.
     */
    LayoutNode&& Placeholder(std::string_view value) && {
        return std::move(Placeholder(value));
    }

    /**
     * @brief Configure the layout width for this element.
     * @param value Layout width to apply.
     * @return This declaration for chained calls.
     */
    LayoutNode& Width(const auto& value) & {
        return Attr("width", value);
    }

    /**
     * @brief Configure the layout width for this element.
     * @param value Layout width to apply.
     * @return This declaration for chained calls.
     */
    LayoutNode&& Width(const auto& value) && {
        return std::move(Width(value));
    }

    /**
     * @brief Configure the layout height for this element.
     * @param value Layout height to apply.
     * @return This declaration for chained calls.
     */
    LayoutNode& Height(const auto& value) & {
        return Attr("height", value);
    }

    /**
     * @brief Configure the layout height for this element.
     * @param value Layout height to apply.
     * @return This declaration for chained calls.
     */
    LayoutNode&& Height(const auto& value) && {
        return std::move(Height(value));
    }

    /**
     * @brief Configure the inner spacing on all edges for this element.
     * @param value Inner spacing on all edges to apply.
     * @return This declaration for chained calls.
     */
    LayoutNode& Padding(const auto& value) & {
        return Attr("padding", value);
    }

    /**
     * @brief Configure the inner spacing on all edges for this element.
     * @param value Inner spacing on all edges to apply.
     * @return This declaration for chained calls.
     */
    LayoutNode&& Padding(const auto& value) && {
        return std::move(Padding(value));
    }

    /**
     * @brief Configure the outer spacing on all edges for this element.
     * @param value Outer spacing on all edges to apply.
     * @return This declaration for chained calls.
     */
    LayoutNode& Margin(const auto& value) & {
        return Attr("margin", value);
    }

    /**
     * @brief Configure the outer spacing on all edges for this element.
     * @param value Outer spacing on all edges to apply.
     * @return This declaration for chained calls.
     */
    LayoutNode&& Margin(const auto& value) && {
        return std::move(Margin(value));
    }

    /**
     * @brief Configure the spacing between adjacent children for this element.
     * @param value Spacing between adjacent children to apply.
     * @return This declaration for chained calls.
     */
    LayoutNode& Gap(const auto& value) & {
        return Attr("gap", value);
    }

    /**
     * @brief Configure the spacing between adjacent children for this element.
     * @param value Spacing between adjacent children to apply.
     * @return This declaration for chained calls.
     */
    LayoutNode&& Gap(const auto& value) && {
        return std::move(Gap(value));
    }

    /**
     * @brief Configure the flex growth factor for this element.
     * @param value Flex growth factor to apply.
     * @return This declaration for chained calls.
     */
    LayoutNode& Grow(float value) & {
        return Attr("flex-grow", value);
    }

    /**
     * @brief Configure the flex growth factor for this element.
     * @param value Flex growth factor to apply.
     * @return This declaration for chained calls.
     */
    LayoutNode&& Grow(float value) && {
        return std::move(Grow(value));
    }

    /**
     * @brief Configure the corner radius for this element.
     * @param value Corner radius to apply.
     * @return This declaration for chained calls.
     */
    LayoutNode& Radius(float value) & {
        return Attr("corner-radius", value);
    }

    /**
     * @brief Configure the corner radius for this element.
     * @param value Corner radius to apply.
     * @return This declaration for chained calls.
     */
    LayoutNode&& Radius(float value) && {
        return std::move(Radius(value));
    }

    /**
     * @brief Corner radii clockwise from top left, matching Figma rectangleCornerRadii.
     * @param topLeft Top left.
     * @param topRight Top right.
     * @param bottomRight Bottom right.
     * @param bottomLeft Bottom left.
     * @return This declaration for chained calls.
     */
    LayoutNode& Radius(float topLeft, float topRight, float bottomRight, float bottomLeft) &;

    /**
     * @brief Corner radii clockwise from top left, matching Figma rectangleCornerRadii.
     * @param topLeft Top left.
     * @param topRight Top right.
     * @param bottomRight Bottom right.
     * @param bottomLeft Bottom left.
     * @return This declaration for chained calls.
     */
    LayoutNode&& Radius(float topLeft, float topRight, float bottomRight, float bottomLeft) && {
        return std::move(Radius(topLeft, topRight, bottomRight, bottomLeft));
    }

    /**
     * @brief Configure the animation declaration for this element.
     * @param value Animation declaration to apply.
     * @return This declaration for chained calls.
     */
    LayoutNode& Animate(std::string_view value) & {
        return Attr("animate", value);
    }

    /**
     * @brief Configure the animation declaration for this element.
     * @param value Animation declaration to apply.
     * @return This declaration for chained calls.
     */
    LayoutNode&& Animate(std::string_view value) && {
        return std::move(Animate(value));
    }

    /**
     * @brief Configure the layer opacity for this element.
     * @param value Layer opacity to apply.
     * @return This declaration for chained calls.
     */
    LayoutNode& Opacity(float value) & {
        return Attr("opacity", value);
    }

    /**
     * @brief Configure the layer opacity for this element.
     * @param value Layer opacity to apply.
     * @return This declaration for chained calls.
     */
    LayoutNode&& Opacity(float value) && {
        return std::move(Opacity(value));
    }

    /**
     * @brief Configure the text size for this element.
     * @param value Text size to apply.
     * @return This declaration for chained calls.
     */
    LayoutNode& FontSize(float value) & {
        return Attr("font-size", value);
    }

    /**
     * @brief Configure the text size for this element.
     * @param value Text size to apply.
     * @return This declaration for chained calls.
     */
    LayoutNode&& FontSize(float value) && {
        return std::move(FontSize(value));
    }

    /**
     * @brief Configure the initial check state for this element.
     * @param value Initial check state to apply.
     * @return This declaration for chained calls.
     */
    LayoutNode& Checked(bool value) & {
        return Attr("checked", value ? "true" : "false");
    }

    /**
     * @brief Configure the initial check state for this element.
     * @param value Initial check state to apply.
     * @return This declaration for chained calls.
     */
    LayoutNode&& Checked(bool value) && {
        return std::move(Checked(value));
    }

    /**
     * @brief Configure the interaction availability for this element.
     * @param value Interaction availability to apply.
     * @return This declaration for chained calls.
     */
    LayoutNode& Enabled(bool value) & {
        return Attr("enabled", value ? "true" : "false");
    }

    /**
     * @brief Configure the interaction availability for this element.
     * @param value Interaction availability to apply.
     * @return This declaration for chained calls.
     */
    LayoutNode&& Enabled(bool value) && {
        return std::move(Enabled(value));
    }

    /**
     * @brief Configure the initial visibility for this element.
     * @param value Initial visibility to apply.
     * @return This declaration for chained calls.
     */
    LayoutNode& Visible(bool value) & {
        return Attr("visible", value ? "true" : "false");
    }

    /**
     * @brief Configure the initial visibility for this element.
     * @param value Initial visibility to apply.
     * @return This declaration for chained calls.
     */
    LayoutNode&& Visible(bool value) && {
        return std::move(Visible(value));
    }

    /**
     * @brief Configure the borderless button style for this element.
     * @param enabled Borderless button style to apply.
     * @return This declaration for chained calls.
     */
    LayoutNode& Borderless(bool enabled = true) & {
        return Attr("borderless", enabled);
    }

    /**
     * @brief Configure the borderless button style for this element.
     * @param enabled Borderless button style to apply.
     * @return This declaration for chained calls.
     */
    LayoutNode&& Borderless(bool enabled = true) && {
        return std::move(Borderless(enabled));
    }

    /**
     * @brief Configure the icon dimensions for this element.
     * @param size Icon dimensions to apply.
     * @return This declaration for chained calls.
     */
    LayoutNode& IconSize(float size) & {
        return Attr("icon-size", size);
    }

    /**
     * @brief Configure the icon dimensions for this element.
     * @param size Icon dimensions to apply.
     * @return This declaration for chained calls.
     */
    LayoutNode&& IconSize(float size) && {
        return std::move(IconSize(size));
    }

    /**
     * @brief Configure the font-dependent icon size for this element.
     * @return This declaration for chained calls.
     */
    LayoutNode& AutoIconSize() & {
        return Attr("icon-size", "auto");
    }

    /**
     * @brief Configure the font-dependent icon size for this element.
     * @return This declaration for chained calls.
     */
    LayoutNode&& AutoIconSize() && {
        return std::move(AutoIconSize());
    }

    /**
     * @brief Configure the spacing between the icon and text for this element.
     * @param gap Gap.
     * @return This declaration for chained calls.
     */
    LayoutNode& IconGap(float gap) & {
        return Attr("icon-gap", gap);
    }

    /**
     * @brief Configure the spacing between the icon and text for this element.
     * @param gap Gap.
     * @return This declaration for chained calls.
     */
    LayoutNode&& IconGap(float gap) && {
        return std::move(IconGap(gap));
    }

    /**
     * @brief Configure the vector symbol or image path for this element.
     * @param nameOrFile Symbol name or image resource path.
     * @return This declaration for chained calls.
     */
    LayoutNode& Icon(std::string_view nameOrFile) &;

    /**
     * @brief Configure the vector symbol or image path for this element.
     * @param nameOrFile Symbol name or image resource path.
     * @return This declaration for chained calls.
     */
    LayoutNode&& Icon(std::string_view nameOrFile) && {
        return std::move(Icon(nameOrFile));
    }

    /**
     * @brief Configure the content alignment on both axes for this element.
     * @return This declaration for chained calls.
     */
    LayoutNode& Center() & {
        return Attr("align-items", "center").Attr("justify-content", "center");
    }

    /**
     * @brief Configure the content alignment on both axes for this element.
     * @return This declaration for chained calls.
     */
    LayoutNode&& Center() && {
        return std::move(Center());
    }

    /**
     * @brief Configure the timing for state changes for this element.
     * @param timing Timing applied when the target state changes.
     * @return This declaration for chained calls.
     */
    LayoutNode& Transition(std::string_view timing = "desktop") & {
        return Attr("transition", timing);
    }

    /**
     * @brief Configure the timing for state changes for this element.
     * @param timing Timing applied when the target state changes.
     * @return This declaration for chained calls.
     */
    LayoutNode&& Transition(std::string_view timing = "desktop") && {
        return std::move(Transition(timing));
    }

    /**
     * @brief Configure the window drag region for this element.
     * @param enabled Window drag region to apply.
     * @return This declaration for chained calls.
     */
    LayoutNode& WindowDrag(bool enabled = true) & {
        return Attr("window-drag", enabled ? "true" : "false");
    }

    /**
     * @brief Configure the window drag region for this element.
     * @param enabled Window drag region to apply.
     * @return This declaration for chained calls.
     */
    LayoutNode&& WindowDrag(bool enabled = true) && {
        return std::move(WindowDrag(enabled));
    }

    /**
     * @brief Configure the destination slot for component expansion for this element.
     * @param name Destination slot for component expansion to apply.
     * @return This declaration for chained calls.
     */
    LayoutNode& InSlot(std::string_view name) & {
        return Attr("slot", name);
    }

    /**
     * @brief Configure the destination slot for component expansion for this element.
     * @param name Destination slot for component expansion to apply.
     * @return This declaration for chained calls.
     */
    LayoutNode&& InSlot(std::string_view name) && {
        return std::move(InSlot(name));
    }

    /**
     * @brief Configure the primary action style for this element.
     * @return This declaration for chained calls.
     */
    LayoutNode& Primary() & {
        return Attr("button-color", "#2563eb").Color("#ffffff");
    }

    /**
     * @brief Configure the primary action style for this element.
     * @return This declaration for chained calls.
     */
    LayoutNode&& Primary() && {
        return std::move(Primary());
    }

    /**
     * @brief Chain initialization steps for each newly built element.
     * @param next Replacement state.
     * @return This declaration for chained calls.
     */
    LayoutNode& AddInitializer(Initializer next);

private:

    /**
     * @brief Measure the number of top-level children contributed by an argument.
     * @return Number of children contributed by this argument.
     */
    static std::size_t ChildCount(const LayoutNode&) {
        return 1;
    }

    /**
     * @brief Measure the number of top-level children contributed by an argument.
     * @param node Node being processed in the hierarchy.
     * @return Number of children contributed by this argument.
     */
    static std::size_t ChildCount(const std::optional<LayoutNode>& node) {
        return node.has_value();
    }

    /**
     * @brief Measure the number of top-level children contributed by an argument.
     * @param nodes Nodes in traversal order.
     * @return Number of children contributed by this argument.
     */
    static std::size_t ChildCount(const std::vector<LayoutNode>& nodes) {
        return nodes.size();
    }

    /**
     * @brief Add child declarations in traversal order, preserving the sibling sequence.
     * @param node Node being processed in the hierarchy.
     */
    void AppendChild(const LayoutNode& node) {
        children_.push_back(node);
    }

    /**
     * @brief Add child declarations in traversal order, preserving the sibling sequence.
     * @param node Node being processed in the hierarchy.
     */
    void AppendChild(LayoutNode&& node) {
        children_.push_back(std::move(node));
    }

    /**
     * @brief Add child declarations in traversal order, preserving the sibling sequence.
     * @param node Node being processed in the hierarchy.
     */
    void AppendChild(std::optional<LayoutNode> node) {
        if (node) {
            children_.push_back(std::move(*node));
        }
    }

    /**
     * @brief Add child declarations in traversal order, preserving the sibling sequence.
     * @param nodes Nodes in traversal order.
     */
    void AppendChild(const std::vector<LayoutNode>& nodes) {
        children_.insert(children_.end(), nodes.begin(), nodes.end());
    }

    /**
     * @brief Add child declarations in traversal order, preserving the sibling sequence.
     * @param nodes Nodes in traversal order.
     */
    void AppendChild(std::vector<LayoutNode>&& nodes) {
        children_.insert(
            children_.end(),
            std::make_move_iterator(nodes.begin()),
            std::make_move_iterator(nodes.end()));
    }
};

}

#endif
