/**
 * @file ui.h
 * @brief Declarative C++ and XML entry points for the desktop UI.
 */
#ifndef NXR_UI_UI_H
#define NXR_UI_UI_H

#include "builder/layout-builder.h"
#include "view/model/bindings.h"
#include "backend/application.h"
#include "backend/window-options.h"
#include "backend/window.h"
#include "view/base/element-group.h"
#include "view/base/element-host.h"

#if !defined(XOS_UI_DISABLE_VIEW_CANVAS)
#include "include/core/SkCanvas.h"
#include "include/core/SkPaint.h"
#endif

#include <ranges>
#include <variant>

namespace XOS::UI::Builder {

inline constexpr std::string_view Fill = "100%";
inline constexpr std::string_view Auto = "auto";
using XOS::UI::WindowBackdrop;
using XOS::UI::WindowAnchor;
using XOS::UI::WindowRole;
inline constexpr auto CPU = RenderMode::CPU;
inline constexpr auto GPU = RenderMode::GPU;

/** Use any tag supplied by the active ViewFactory, including application controls. */
[[nodiscard]] inline LayoutNode View(std::string_view tag) {
    return {.name_ = std::string(tag)};
}

#if !defined(XOS_UI_DISABLE_VIEW_CANVAS)
/** Custom Skia content in element-local logical coordinates. */
[[nodiscard]] LayoutNode Canvas(std::function<void(SkCanvas&, const SkRect&)> draw);
#endif

[[nodiscard]] inline LayoutNode Column() { return View("Column"); }
[[nodiscard]] inline LayoutNode Row() { return View("Row"); }
[[nodiscard]] inline LayoutNode Text(std::string_view text) { return View("Text").Attr("text", text); }
[[nodiscard]] inline LayoutNode Button(std::string_view text = {}) { return View("Button").Attr("text", text); }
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

[[nodiscard]] inline LayoutNode Slider(float value) { return View("Slider").Value(value); }
[[nodiscard]] inline LayoutNode ProgressBar(float value) { return View("ProgressBar").Value(value); }
[[nodiscard]] inline LayoutNode ComboBox(std::string_view items) { return View("ComboBox").Attr("items", items); }
[[nodiscard]] inline LayoutNode SegmentedControl(std::string_view items) {
    return View("SegmentedControl").Attr("items", items);
}
[[nodiscard]] inline LayoutNode Breadcrumb(std::string_view items) {
    return View("Breadcrumb").Attr("items", items);
}
[[nodiscard]] inline LayoutNode Toast(std::string_view title, std::string_view message = {}) {
    return View("Toast").Attr("title", title).Attr("message", message);
}
[[nodiscard]] inline LayoutNode TableView(std::string_view model, std::string_view columns) {
    return View("TableView").Model(model).Attr("columns", columns);
}
[[nodiscard]] inline LayoutNode TreeTableView(std::string_view model, std::string_view columns) {
    return View("TreeTableView").Model(model).Attr("columns", columns);
}
[[nodiscard]] inline LayoutNode ToolBar(std::string_view commands) {
    return View("ToolBar").Attr("bind-commands", commands);
}
[[nodiscard]] inline LayoutNode MenuBar(std::string_view menus) {
    return View("MenuBar").Attr("bind-menus", menus);
}
[[nodiscard]] inline LayoutNode GridView(std::string_view model) { return View("GridView").Model(model); }
[[nodiscard]] inline LayoutNode ListView(std::string_view model) { return View("ListView").Model(model); }
[[nodiscard]] inline LayoutNode ScrollView() { return View("ScrollView"); }

/** Build an optional child only when requested. No placeholder occupies a layout slot. */
template<class Factory>
[[nodiscard]] std::optional<LayoutNode> If(bool condition, Factory&& build) {
    if (!condition) return std::nullopt;
    return std::invoke(std::forward<Factory>(build));
}

/** Materialize a range once. The layout retains neither the range nor its factory. */
template<std::ranges::input_range Range, class Factory>
[[nodiscard]] std::vector<LayoutNode> ForEach(Range&& items, Factory&& build) {
    std::vector<LayoutNode> nodes;
    if constexpr (std::ranges::sized_range<Range>) nodes.reserve(std::ranges::size(items));
    for (auto&& item : items) nodes.emplace_back(std::invoke(build, std::forward<decltype(item)>(item)));
    return nodes;
}

/** A template insertion point. Children with no slot name use the default slot. */
[[nodiscard]] inline LayoutNode Slot(std::string_view name = {}) {
    return View("Slot").Attr("name", name);
}

/** Responsive rows of equal basis cells. The last row shares remaining space. */
template<class... Nodes>
[[nodiscard]] LayoutNode Grid(float cellWidth, Nodes&&... items) {
    auto grid = Row().Attr("flex-wrap", "wrap");
    grid.Children(std::forward<Nodes>(items)...);
    for (auto& item : grid.children_) {
        item = Column().Attr("flex-basis", cellWidth).Grow(1).Attr("flex-shrink", 1)
            .Children(std::move(item));
    }
    return grid;
}

/**
 * @brief Create an independent native component tree without a window or script engine.
 * @param xml UTF-8 markup containing exactly one root element.
 * @param error Diagnostic on failure, cleared on success.
 * @param options Optional component registry, themes, asset base and action handlers.
 * @return Shared detached root or null if any node fails validation.
 */
[[nodiscard]] inline std::shared_ptr<Element> FromXml(
    std::string_view xml, std::string& error, const LayoutOptions& options = {}) {
    return BuildLayoutXml(xml, options, error);
}

/** A document keeps its root alive. Construct it inside callbacks to avoid ownership cycles. */
class Document {
public:
    explicit Document(std::shared_ptr<Element> root) : root_(std::move(root)) {}
    explicit Document(const ElementHost& host) : Document(host.GetRoot()) {}
    explicit Document(const ViewEvent& event);

    [[nodiscard]] const std::shared_ptr<Element>& Root() const noexcept { return root_; }
    [[nodiscard]] std::shared_ptr<Element> GetElementById(std::string_view id) const;
    /** Only #id selectors are supported. Use GetElementById for a literal identifier. */
    template<class T = Element>
    [[nodiscard]] std::shared_ptr<T> QuerySelector(std::string_view selector) const {
        if (!selector.starts_with('#')) return {};
        return std::dynamic_pointer_cast<T>(GetElementById(selector.substr(1)));
    }
    /** Build before attaching. Pass the same layout options for custom factories, actions and themes. */
    [[nodiscard]] std::shared_ptr<Element> AppendChild(
        Element& parent, const LayoutNode& node, std::string& error, const LayoutOptions& options = {}) const;
    /**
     * @brief Attach a previously constructed subtree without rebuilding it.
     * @param parent Container in this document.
     * @param child Detached root, retained by the parent on success.
     * @param error Diagnostic on failure, cleared on success.
     * @return The same root or null if insertion is invalid.
     */
    [[nodiscard]] std::shared_ptr<Element> AppendChild(
        Element& parent, const std::shared_ptr<Element>& child, std::string& error) const;
    [[nodiscard]] std::shared_ptr<Element> InsertBefore(
        Element& sibling, const LayoutNode& node, std::string& error, const LayoutOptions& options = {}) const;

private:
    std::shared_ptr<Element> root_;
    [[nodiscard]] std::shared_ptr<Element> Insert(
        Element& parent, Element* before, const LayoutNode* node, std::shared_ptr<Element> child,
        std::string& error, const LayoutOptions& options) const;
};

/** Resolve a typed target inside the current event's view tree, with no global registry. */
template<class T = Element>
[[nodiscard]] std::shared_ptr<T> Find(const ViewEvent& event, std::string_view id) {
    return std::dynamic_pointer_cast<T>(Document(event).GetElementById(id));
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

    /**
     * @brief Set the desktop listing policy before opening the window.
     * @param role Normal application window or tool window.
     * @return This window declaration.
     */
    Window& Role(WindowRole role) {
        window_.SetRole(role);
        return *this;
    }

    /** Choose the system material. Without an override the root declaration is used. */
    Window& Glass(WindowBackdrop role = WindowBackdrop::WINDOW);

    /** Request a frosted desktop backdrop before opening the native window. */
    Window& FrostedGlass(bool enabled = true) {
        return Glass(enabled ? WindowBackdrop::GLASS : WindowBackdrop::NONE);
    }
    Window& CustomTitleBar(bool custom = true);
    Window& Place(WindowAnchor anchor) { window_.anchor_ = anchor; return *this; }
    Window& Focusable(bool enabled) { window_.focusable_ = enabled; return *this; }
    Window& OnPointer(XOS::UI::Window::PointerHandler handler) {
        pointer_handler_ = std::move(handler);
        return *this;
    }
    Window& Options(LayoutOptions options);
    Window& Bind(std::shared_ptr<Bindings> bindings) {
        options_.bindings_ = std::move(bindings);
        return *this;
    }
    /** Local reusable layout, available to Content, Xml and File on this window. */
    Window& Component(std::string_view name, LayoutNode layout) {
        components_.insert_or_assign(std::string(name), std::move(layout));
        return *this;
    }
    /** Register an application control locally for both C++ and XML. */
    template<class T> requires std::derived_from<T, Element> && std::default_initializable<T>
    Window& Component(std::string_view tag) {
        return Component(tag, [] { return std::make_shared<T>(); });
    }
    Window& Component(std::string_view tag, std::function<std::shared_ptr<Element>()> make) {
        constructors_.insert_or_assign(std::string(tag), std::move(make));
        return *this;
    }
    Window& Action(std::string_view name, LayoutAction handler);
    Window& Action(std::string_view name, std::function<void()> handler);

    /** Build without a desktop for inspection, embedding or tests. */
    [[nodiscard]] std::shared_ptr<Element> Build(std::string& error) const;
    [[nodiscard]] std::shared_ptr<ElementHost> Open(Application& app, std::string& error) const;
    /** Print a diagnostic on failure and return a process exit code. */
    int Show() const;

private:
    WindowOptions window_;
    XOS::UI::Window::PointerHandler pointer_handler_;
    bool override_backdrop_ = false;
    LayoutOptions options_;
    LayoutActions actions_;
    LayoutComponents components_;
    std::map<std::string, std::function<std::shared_ptr<Element>()>, std::less<>> constructors_;
    struct InvalidXml { std::string error_; };
    std::variant<std::monostate, LayoutNode, InvalidXml, std::filesystem::path> source_;
};

}

#endif
