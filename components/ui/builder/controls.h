/**
 * @file controls.h
 * @brief Declare built-in elements and compose child lists without creating a window.
 */

#ifndef XOS_UI_BUILDER_CONTROLS_H
#define XOS_UI_BUILDER_CONTROLS_H

#include "layout-node.h"

#if !defined(XOS_UI_DISABLE_VIEW_CANVAS)
#include "include/core/SkCanvas.h"
#include "include/core/SkPaint.h"
#endif

#include <functional>
#include <optional>
#include <ranges>
#include <string_view>
#include <utility>
#include <vector>

namespace XOS::UI::Builder {

/**
 * @brief Size a layout dimension to the available parent extent.
 */
inline constexpr std::string_view Fill = "100%";

/**
 * @brief Let layout determine the size from content and flex constraints.
 */
inline constexpr std::string_view Auto = "auto";

/**
 * @brief Use any tag supplied by the active ViewFactory, including application controls.
 * @param tag Case-sensitive control name registered with the view factory.
 * @return An owned declaration for the layout builder.
 */
[[nodiscard]] LayoutNode View(std::string_view tag);

#if !defined(XOS_UI_DISABLE_VIEW_CANVAS)
/**
 * @brief Custom Skia content in element-local logical coordinates.
 * @param draw Callback retained by the canvas and invoked during painting.
 * @return An owned declaration for the layout builder.
 */
[[nodiscard]] LayoutNode Canvas(std::function<void(SkCanvas&, const SkRect&)> draw);
#endif

/**
 * @brief Describe a column element for the layout builder.
 * @return An owned declaration for the layout builder.
 */
[[nodiscard]] LayoutNode Column();

/**
 * @brief Describe a row element for the layout builder.
 * @return An owned declaration for the layout builder.
 */
[[nodiscard]] LayoutNode Row();

/**
 * @brief Describe a text element for the layout builder.
 * @param text Text supplied by the caller.
 * @return An owned declaration for the layout builder.
 */
[[nodiscard]] LayoutNode Text(std::string_view text);

/**
 * @brief Describe a button element for the layout builder.
 * @param text Text supplied by the caller.
 * @return An owned declaration for the layout builder.
 */
[[nodiscard]] LayoutNode Button(std::string_view text = {});

/**
 * @brief Describe a check box element for the layout builder.
 * @param text Text supplied by the caller.
 * @return An owned declaration for the layout builder.
 */
[[nodiscard]] LayoutNode CheckBox(std::string_view text);

/**
 * @brief Describe a switch element for the layout builder.
 * @param text Text supplied by the caller.
 * @return An owned declaration for the layout builder.
 */
[[nodiscard]] LayoutNode Switch(std::string_view text);

/**
 * @brief Describe a input element for the layout builder.
 * @param placeholder Placeholder.
 * @return An owned declaration for the layout builder.
 */
[[nodiscard]] LayoutNode Input(std::string_view placeholder = {});

/**
 * @brief Describe a password element for the layout builder.
 * @param placeholder Placeholder.
 * @return An owned declaration for the layout builder.
 */
[[nodiscard]] LayoutNode Password(std::string_view placeholder = {});

/**
 * @brief Describe a image element for the layout builder.
 * @param path File path or resource identifier.
 * @return An owned declaration for the layout builder.
 */
[[nodiscard]] LayoutNode Image(std::string_view path);

/**
 * @brief Describe a slider element for the layout builder.
 * @param value New property value.
 * @return An owned declaration for the layout builder.
 */
[[nodiscard]] LayoutNode Slider(float value);

/**
 * @brief Describe a progress bar element for the layout builder.
 * @param value New property value.
 * @return An owned declaration for the layout builder.
 */
[[nodiscard]] LayoutNode ProgressBar(float value);

/**
 * @brief Describe a combo box element for the layout builder.
 * @param items Entries in display order.
 * @return An owned declaration for the layout builder.
 */
[[nodiscard]] LayoutNode ComboBox(std::string_view items);

/**
 * @brief Describe a segmented control element for the layout builder.
 * @param items Entries in display order.
 * @return An owned declaration for the layout builder.
 */
[[nodiscard]] LayoutNode SegmentedControl(std::string_view items);

/**
 * @brief Describe a breadcrumb element for the layout builder.
 * @param items Entries in display order.
 * @return An owned declaration for the layout builder.
 */
[[nodiscard]] LayoutNode Breadcrumb(std::string_view items);

/**
 * @brief Describe a toast element for the layout builder.
 * @param title User-visible title.
 * @param message User-visible message text.
 * @return An owned declaration for the layout builder.
 */
[[nodiscard]] LayoutNode Toast(std::string_view title, std::string_view message = {});

/**
 * @brief Describe a table view element for the layout builder.
 * @param model Model supplying the row data.
 * @param columns Column definitions in display order.
 * @return An owned declaration for the layout builder.
 */
[[nodiscard]] LayoutNode TableView(std::string_view model, std::string_view columns);

/**
 * @brief Describe a tree table view element for the layout builder.
 * @param model Model supplying the row data.
 * @param columns Column definitions in display order.
 * @return An owned declaration for the layout builder.
 */
[[nodiscard]] LayoutNode TreeTableView(std::string_view model, std::string_view columns);

/**
 * @brief Describe a tool bar element for the layout builder.
 * @param commands Commands in display order.
 * @return An owned declaration for the layout builder.
 */
[[nodiscard]] LayoutNode ToolBar(std::string_view commands);

/**
 * @brief Describe a menu bar element for the layout builder.
 * @param menus Registered menu names in display order.
 * @return An owned declaration for the layout builder.
 */
[[nodiscard]] LayoutNode MenuBar(std::string_view menus);

/**
 * @brief Describe a grid view element for the layout builder.
 * @param model Model supplying the row data.
 * @return An owned declaration for the layout builder.
 */
[[nodiscard]] LayoutNode GridView(std::string_view model);

/**
 * @brief Describe a list view element for the layout builder.
 * @param model Model supplying the row data.
 * @return An owned declaration for the layout builder.
 */
[[nodiscard]] LayoutNode ListView(std::string_view model);

/**
 * @brief Describe a scroll view element for the layout builder.
 * @return An owned declaration for the layout builder.
 */
[[nodiscard]] LayoutNode ScrollView();

/**
 * @brief Build an optional child only when requested. No placeholder occupies a layout slot.
 * @param condition Invoke the factory only when this condition is true.
 * @param build Factory invoked once to produce the optional child.
 * @return The child declaration when enabled, otherwise no value.
 */
template <class Factory>
[[nodiscard]] std::optional<LayoutNode> If(bool condition, Factory&& build) {
    if (!condition) {
        return std::nullopt;
    }
    return std::invoke(std::forward<Factory>(build));
}

/**
 * @brief Materialize a range once. The layout retains neither the range nor its factory.
 * @param items Entries in display order.
 * @param build Factory invoked once per input item in traversal order.
 * @return Owned child declarations in input order.
 */
template <std::ranges::input_range Range, class Factory>
[[nodiscard]] std::vector<LayoutNode> ForEach(Range&& items, Factory&& build) {
    std::vector<LayoutNode> nodes;
    if constexpr (std::ranges::sized_range<Range>) {
        nodes.reserve(std::ranges::size(items));
    }
    for (auto&& item : items) {
        nodes.emplace_back(std::invoke(build, std::forward<decltype(item)>(item)));
    }
    return nodes;
}

/**
 * @brief A template insertion point. Children with no slot name use the default slot.
 * @param name Name used for lookup.
 * @return An owned declaration for the layout builder.
 */
[[nodiscard]] LayoutNode Slot(std::string_view name = {});

/**
 * @brief Responsive rows of equal basis cells. The last row shares remaining space.
 * @param cellWidth Initial cell width in logical pixels before flex distribution.
 * @param items Child declarations placed into cells in argument order.
 * @return An owned declaration for the layout builder.
 */
template <class... Nodes>
[[nodiscard]] LayoutNode Grid(float cellWidth, Nodes&&... items) {
    auto grid = Row().Attr("flex-wrap", "wrap");
    grid.Children(std::forward<Nodes>(items)...);
    for (auto& item : grid.children_) {
        item = Column()
                   .Attr("flex-basis", cellWidth)
                   .Grow(1)
                   .Attr("flex-shrink", 1)
                   .Children(std::move(item));
    }
    return grid;
}

}  // namespace XOS::UI::Builder

#endif  // XOS_UI_BUILDER_CONTROLS_H
