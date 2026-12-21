/**
 * @file ui.h
 * @brief Declarative C++ and XML entry points for the desktop UI.
 */
#ifndef NXR_UI_UI_H
#define NXR_UI_UI_H

#include "builder/layout-builder.h"
#include "backend/application.h"
#include "backend/window-options.h"
#include "view/base/element-group.h"
#include "view/base/element-host.h"

#include <variant>

namespace XOS::UI::Builder {

inline constexpr std::string_view Fill = "100%";
inline constexpr std::string_view Auto = "auto";
using XOS::UI::WindowBackdrop;
inline constexpr auto CPU = RenderMode::CPU;
inline constexpr auto GPU = RenderMode::GPU;

/** Use any tag supplied by the active ViewFactory, including application controls. */
[[nodiscard]] inline LayoutNode View(std::string_view tag) {
    return {.name_ = std::string(tag)};
}

[[nodiscard]] inline LayoutNode Column() { return View("Column"); }
[[nodiscard]] inline LayoutNode Row() { return View("Row"); }
[[nodiscard]] inline LayoutNode Text(std::string_view text) { return View("Text").Attr("text", text); }
[[nodiscard]] inline LayoutNode Button(std::string_view text) { return View("Button").Attr("text", text); }
[[nodiscard]] inline LayoutNode CheckBox(std::string_view text) {
    return View("CheckBox").Attr("text", text);
}
[[nodiscard]] inline LayoutNode Switch(std::string_view text) {
    return View("Switch").Attr("text", text);
}
[[nodiscard]] inline LayoutNode Input(std::string_view placeholder = {}) {
    auto node = View("Input");
    if (!placeholder.empty()) node.Placeholder(placeholder);
    return node;
}
[[nodiscard]] inline LayoutNode Password(std::string_view placeholder = {}) {
    auto node = View("Password");
    if (!placeholder.empty()) node.Placeholder(placeholder);
    return node;
}
[[nodiscard]] inline LayoutNode Image(std::string_view path) {
    return View("ImageView").Attr("src", path);
}

/** Resolve a typed target inside the current event's view tree, with no global registry. */
template<class T = Element>
[[nodiscard]] std::shared_ptr<T> Find(const ViewEvent& event, std::string_view id) {
    auto* root = &event.GetTarget();
    while (root->GetParent()) root = root->GetParent();
    if (id.empty()) return {};
    if (root->GetId() == id) return std::dynamic_pointer_cast<T>(root->weak_from_this().lock());
    auto* group = dynamic_cast<ElementGroup*>(root);
    return group ? std::dynamic_pointer_cast<T>(group->FindViewById(id)) : nullptr;
}

/** Configure one window. Show owns a single event loop. Open joins an existing application. */
class Window {
public:
    explicit Window(std::string_view title, int width = 800, int height = 600);
    explicit Window(WindowOptions options);

    Window& Content(LayoutNode root);
    /** Parse once and retain the declaration or its diagnostic for subsequent builds. */
    Window& Xml(std::string_view xml);
    Window& File(std::filesystem::path file);
    Window& Renderer(RenderMode mode);
    /** Choose the system material. Without an override the root declaration is used. */
    Window& Glass(WindowBackdrop role = WindowBackdrop::WINDOW);
    Window& CustomTitleBar(bool custom = true);
    Window& Options(LayoutOptions options);
    Window& Action(std::string_view name, LayoutAction handler);
    Window& Action(std::string_view name, std::function<void()> handler);

    /** Build without a desktop for inspection, embedding or tests. */
    [[nodiscard]] std::shared_ptr<Element> Build(std::string& error) const;
    [[nodiscard]] std::shared_ptr<ElementHost> Open(Application& app, std::string& error) const;
    /** Print a diagnostic on failure and return a process exit code. */
    int Show() const;

private:
    WindowOptions window_;
    bool override_backdrop_ = false;
    LayoutOptions options_;
    LayoutActions actions_;
    struct InvalidXml { std::string error_; };
    std::variant<std::monostate, LayoutNode, InvalidXml, std::filesystem::path> source_;
};

}

#endif
