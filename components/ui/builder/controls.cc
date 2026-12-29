/**
 * @file controls.cc
 * @brief Map the C++ control factories to the same properties used by XML.
 */

#include "controls.h"

#if !defined(XOS_UI_DISABLE_VIEW_CANVAS)
#include "../view/controller/basic/canvas.h"
#endif

#include <string>
#include <utility>

namespace XOS::UI::Builder {

/**
 * @brief Use any tag supplied by the active ViewFactory, including application controls.
 * @param tag Case-sensitive control name registered with the view factory.
 * @return An owned declaration for the layout builder.
 */
LayoutNode View(std::string_view tag) {
    return {.name_ = std::string(tag)};
}

/**
 * @brief Describe a column element for the layout builder.
 * @return An owned declaration for the layout builder.
 */
LayoutNode Column() {
    return View("Column");
}

/**
 * @brief Describe a row element for the layout builder.
 * @return An owned declaration for the layout builder.
 */
LayoutNode Row() {
    return View("Row");
}

/**
 * @brief Describe a text element for the layout builder.
 * @param text Text supplied by the caller.
 * @return An owned declaration for the layout builder.
 */
LayoutNode Text(std::string_view text) {
    return View("Text").Attr("text", text);
}

/**
 * @brief Describe a button element for the layout builder.
 * @param text Text supplied by the caller.
 * @return An owned declaration for the layout builder.
 */
LayoutNode Button(std::string_view text) {
    return View("Button").Attr("text", text);
}

/**
 * @brief Describe a check box element for the layout builder.
 * @param text Text supplied by the caller.
 * @return An owned declaration for the layout builder.
 */
LayoutNode CheckBox(std::string_view text) {
    return View("CheckBox").Attr("text", text);
}

/**
 * @brief Describe a switch element for the layout builder.
 * @param text Text supplied by the caller.
 * @return An owned declaration for the layout builder.
 */
LayoutNode Switch(std::string_view text) {
    return View("Switch").Attr("text", text);
}

/**
 * @brief Describe a input element for the layout builder.
 * @param placeholder Placeholder.
 * @return An owned declaration for the layout builder.
 */
LayoutNode Input(std::string_view placeholder) {
    auto node = View("Input");
    if (!placeholder.empty()) {
        node.Placeholder(placeholder);
    }
    return node;
}

/**
 * @brief Describe a password element for the layout builder.
 * @param placeholder Placeholder.
 * @return An owned declaration for the layout builder.
 */
LayoutNode Password(std::string_view placeholder) {
    auto node = View("Password");
    if (!placeholder.empty()) {
        node.Placeholder(placeholder);
    }
    return node;
}

/**
 * @brief Describe a image element for the layout builder.
 * @param path File path or resource identifier.
 * @return An owned declaration for the layout builder.
 */
LayoutNode Image(std::string_view path) {
    return View("ImageView").Attr("src", path);
}

/**
 * @brief Describe a slider element for the layout builder.
 * @param value New property value.
 * @return An owned declaration for the layout builder.
 */
LayoutNode Slider(float value) {
    return View("Slider").Value(value);
}

/**
 * @brief Describe a progress bar element for the layout builder.
 * @param value New property value.
 * @return An owned declaration for the layout builder.
 */
LayoutNode ProgressBar(float value) {
    return View("ProgressBar").Value(value);
}

/**
 * @brief Describe a combo box element for the layout builder.
 * @param items Entries in display order.
 * @return An owned declaration for the layout builder.
 */
LayoutNode ComboBox(std::string_view items) {
    return View("ComboBox").Attr("items", items);
}

/**
 * @brief Describe a segmented control element for the layout builder.
 * @param items Entries in display order.
 * @return An owned declaration for the layout builder.
 */
LayoutNode SegmentedControl(std::string_view items) {
    return View("SegmentedControl").Attr("items", items);
}

/**
 * @brief Describe a breadcrumb element for the layout builder.
 * @param items Entries in display order.
 * @return An owned declaration for the layout builder.
 */
LayoutNode Breadcrumb(std::string_view items) {
    return View("Breadcrumb").Attr("items", items);
}

/**
 * @brief Describe a toast element for the layout builder.
 * @param title User-visible title.
 * @param message User-visible message text.
 * @return An owned declaration for the layout builder.
 */
LayoutNode Toast(std::string_view title, std::string_view message) {
    return View("Toast").Attr("title", title).Attr("message", message);
}

/**
 * @brief Describe a table view element for the layout builder.
 * @param model Model supplying the row data.
 * @param columns Column definitions in display order.
 * @return An owned declaration for the layout builder.
 */
LayoutNode TableView(std::string_view model, std::string_view columns) {
    return View("TableView").Model(model).Attr("columns", columns);
}

/**
 * @brief Describe a tree table view element for the layout builder.
 * @param model Model supplying the row data.
 * @param columns Column definitions in display order.
 * @return An owned declaration for the layout builder.
 */
LayoutNode TreeTableView(std::string_view model, std::string_view columns) {
    return View("TreeTableView").Model(model).Attr("columns", columns);
}

/**
 * @brief Describe a tool bar element for the layout builder.
 * @param commands Commands in display order.
 * @return An owned declaration for the layout builder.
 */
LayoutNode ToolBar(std::string_view commands) {
    return View("ToolBar").Attr("bind-commands", commands);
}

/**
 * @brief Describe a menu bar element for the layout builder.
 * @param menus Registered menu names in display order.
 * @return An owned declaration for the layout builder.
 */
LayoutNode MenuBar(std::string_view menus) {
    return View("MenuBar").Attr("bind-menus", menus);
}

/**
 * @brief Describe a grid view element for the layout builder.
 * @param model Model supplying the row data.
 * @return An owned declaration for the layout builder.
 */
LayoutNode GridView(std::string_view model) {
    return View("GridView").Model(model);
}

/**
 * @brief Describe a list view element for the layout builder.
 * @param model Model supplying the row data.
 * @return An owned declaration for the layout builder.
 */
LayoutNode ListView(std::string_view model) {
    return View("ListView").Model(model);
}

/**
 * @brief Describe a scroll view element for the layout builder.
 * @return An owned declaration for the layout builder.
 */
LayoutNode ScrollView() {
    return View("ScrollView");
}

/**
 * @brief A template insertion point. Children with no slot name use the default slot.
 * @param name Name used for lookup.
 * @return An owned declaration for the layout builder.
 */
LayoutNode Slot(std::string_view name) {
    return View("Slot").Attr("name", name);
}

#if !defined(XOS_UI_DISABLE_VIEW_CANVAS)
/**
 * @brief Custom Skia content in element-local logical coordinates.
 * @param draw Callback retained by the canvas and invoked during painting.
 * @return An owned declaration for the layout builder.
 */
LayoutNode Canvas(std::function<void(SkCanvas&, const SkRect&)> draw) {
    return View("CanvasView").OnCreate<CanvasView>([draw = std::move(draw)](CanvasView& canvas) {
        canvas.SetDrawHandler(draw);
    });
}
#endif

}  // namespace XOS::UI::Builder
