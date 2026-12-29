/**
 * @file window-builder.cc
 * @brief Build a window from C++ content, XML text or a layout resource.
 */

#include "window-builder.h"

#include "view-factory.h"

#include <cstdio>
#include <cstdlib>
#include <optional>
#include <utility>

namespace XOS::UI::Builder {

/**
 * @brief Set the desktop listing policy before opening the window.
 * @param role Normal application window or tool window.
 * @return This window declaration.
 */
Window& Window::Role(WindowRole role) {
    window_.SetRole(role);
    return *this;
}

/**
 * @brief Request a frosted desktop backdrop before opening the native window.
 * @param enabled Whether the feature is active.
 * @return This window for chained calls.
 */
Window& Window::FrostedGlass(bool enabled) {
    return Glass(enabled ? WindowBackdrop::GLASS : WindowBackdrop::NONE);
}

/**
 * @brief Request work-area placement. A compositor may deny absolute positioning.
 * @param anchor Alignment within the display work area.
 * @return This window for chained calls.
 */
Window& Window::Place(WindowAnchor anchor) {
    window_.anchor_ = anchor;
    return *this;
}

/**
 * @brief Configure whether the native window can acquire focus.
 * @param enabled Whether the feature is active.
 * @return This window for chained calls.
 */
Window& Window::Focusable(bool enabled) {
    window_.focusable_ = enabled;
    return *this;
}

/**
 * @brief Register the pointer callback installed on the native window when it opens.
 * @param handler Callback to register for the requested operation.
 * @return This window for chained calls.
 */
Window& Window::OnPointer(XOS::UI::Window::PointerHandler handler) {
    pointer_handler_ = std::move(handler);
    return *this;
}

/**
 * @brief Configure the binding scope for this window.
 * @param bindings Shared registry kept available for the lifetime of the host.
 * @return This window for chained calls.
 */
Window& Window::Bind(std::shared_ptr<Bindings> bindings) {
    options_.bindings_ = std::move(bindings);
    return *this;
}

/**
 * @brief Local reusable layout, available to Content, Xml and File on this window.
 * @param name Reusable component definition to apply.
 * @param layout Owned subtree copied into each instance of this component.
 * @return This window for chained calls.
 */
Window& Window::Component(std::string_view name, LayoutNode layout) {
    components_.insert_or_assign(std::string(name), std::move(layout));
    return *this;
}

/**
 * @brief Configure the reusable component definition for this window.
 * @param tag Case-sensitive control name registered with the view factory.
 * @param make Factory invoked once for each instance of the tag.
 * @return This window for chained calls.
 */
Window& Window::Component(std::string_view tag, std::function<std::shared_ptr<Element>()> make) {
    constructors_.insert_or_assign(std::string(tag), std::move(make));
    return *this;
}

/**
 * @brief Initialize the window.
 * @param title User-visible title.
 * @param width Horizontal extent in the target coordinate space.
 * @param height Vertical extent in the target coordinate space.
 */
Window::Window(std::string_view title, int width, int height) {
    window_.title_  = title;
    window_.width_  = width;
    window_.height_ = height;
}

/**
 * @brief Initialize the window with the supplied options.
 * @param options Configuration for this request.
 */
Window::Window(WindowOptions options) : window_(std::move(options)) {
}

/**
 * @brief Configure the root content declaration for this window.
 * @param root Root of the hierarchy.
 * @return This window for chained calls.
 */
Window& Window::Content(LayoutNode root) {
    source_ = std::move(root);
    return *this;
}

/**
 * @brief Parse once and retain the declaration or its diagnostic for subsequent builds.
 * @param xml XML text containing the declaration.
 * @return This window for chained calls.
 */
Window& Window::Xml(std::string_view xml) {
    std::string error;
    if (auto parsed = ParseLayoutXml(xml, error)) {
        source_ = std::move(*parsed);
    } else {
        source_ = InvalidXml{std::move(error)};
    }
    return *this;
}

/**
 * @brief Configure the XML source path for this window.
 * @param path File path or resource identifier.
 * @return This window for chained calls.
 */
Window& Window::File(std::filesystem::path path) {
    source_ = std::move(path);
    return *this;
}

/**
 * @brief Configure the rendering mode for this window.
 * @param mode CPU rasterization or hardware-accelerated rendering.
 * @return This window for chained calls.
 */
Window& Window::Renderer(RenderMode mode) {
    window_.render_mode_ = mode;
    return *this;
}

/**
 * @brief Choose the system material. Without an override the root declaration is used.
 * @param role Requested backdrop material for this window.
 * @return This window for chained calls.
 */
Window& Window::Glass(WindowBackdrop role) {
    window_.backdrop_  = role;
    override_backdrop_ = true;
    return *this;
}

/**
 * @brief Configure the client-drawn title bar policy for this window.
 * @param custom True to draw window controls inside the client area.
 * @return This window for chained calls.
 */
Window& Window::CustomTitleBar(bool custom) {
    window_.custom_title_bar_ = custom;
    return *this;
}

/**
 * @brief Set the layout options used when building the element tree.
 * @param options Configuration for this request.
 * @return This window for chained calls.
 */
Window& Window::Options(LayoutOptions options) {
    options_ = std::move(options);
    return *this;
}

/**
 * @brief Configure the named action handler for this window.
 * @param name Named action handler to apply.
 * @param handler Callback to register for the requested operation.
 * @return This window for chained calls.
 */
Window& Window::Action(std::string_view name, LayoutAction handler) {
    actions_.insert_or_assign(std::string(name), std::move(handler));
    return *this;
}

/**
 * @brief Configure the named action handler for this window.
 * @param name Named action handler to apply.
 * @param handler Callback to register for the requested operation.
 * @return This window for chained calls.
 */
Window& Window::Action(std::string_view name, std::function<void()> handler) {
    if (!handler) {
        return Action(name, LayoutAction{});
    }
    return Action(name, [call = std::move(handler)](ViewEvent&) { call(); });
}

/**
 * @brief Build without a desktop for inspection, embedding or tests.
 * @param error Receives diagnostic text on failure.
 * @return Shared element, or null if unavailable.
 */
std::shared_ptr<Element> Window::Build(std::string& error) const {
    auto             options = options_;
    LayoutComponents components;
    if (!components_.empty()) {
        if (options.components_) {
            components = components_;
            components.insert(options.components_->begin(), options.components_->end());
            options.components_ = &components;
        } else {
            options.components_ = &components_;
        }
    }
    std::optional<ViewFactory> factory;
    if (!constructors_.empty()) {
        if (options.factory_) {
            factory.emplace(*options.factory_);
        } else {
            factory.emplace();
        }
        for (const auto& [tag, make] : constructors_) {
            if ((options.components_ && options.components_->contains(tag)) ||
                !factory->Register(tag, make)) {
                error = "Invalid or conflicting component '" + tag + "'";
                return {};
            }
        }
        options.factory_ = &*factory;
    }
    LayoutActions merged;
    if (!actions_.empty()) {
        if (options.actions_) {
            merged = actions_;
            merged.insert(options.actions_->begin(), options.actions_->end());
            options.actions_ = &merged;
        } else {
            options.actions_ = &actions_;
        }
    }
    std::shared_ptr<Element> root;
    if (const auto* node = std::get_if<LayoutNode>(&source_)) {
        root = BuildLayout(*node, options, error);
    } else if (const auto* failure = std::get_if<InvalidXml>(&source_)) {
        error = failure->error_;
    } else if (const auto* path = std::get_if<std::filesystem::path>(&source_)) {
        root = BuildLayoutFile(*path, options, error);
    } else {
        error = "Window needs Content, Xml or File";
    }
    if (root && (override_backdrop_ || window_.backdrop_ != WindowBackdrop::NONE) &&
        !root->SetWindowBackdrop(window_.backdrop_)) {
        error = "invalid window-backdrop for the layout root";
        return {};
    }
    return root;
}

/**
 * @brief Open a native window from its configured content and options.
 * @param app Application responsible for dispatching window events.
 * @param error Receives diagnostic text on failure.
 * @return Shared element host, or null if unavailable.
 */
std::shared_ptr<ElementHost> Window::Open(Application& app, std::string& error) const {
    auto root = Build(error);
    if (!root) {
        return {};
    }
    auto host = ElementHost::OpenWindow(app, window_, std::move(root));
    if (!host) {
        error = "could not open the native window";
        return {};
    }
    if (pointer_handler_) {
        host->GetWindow()->SetPointerHandler(pointer_handler_);
    }
    if (options_.theme_session_) {
        host->SetThemeSession(options_.theme_session_);
    }
    if (options_.bindings_) {
        host->SetBindings(options_.bindings_);
    }
    return host;
}

/**
 * @brief Print a diagnostic on failure and return a process exit code.
 * @return EXIT_SUCCESS after the loop exits, or EXIT_FAILURE if startup fails.
 */
int Window::Show() const {
    auto        app = Application::Create();
    std::string error;
    const auto  host = app ? Open(*app, error) : nullptr;
    if (!host) {
        std::fprintf(stderr, "UI window: %s\n", app ? error.c_str() : "desktop unavailable");
        return EXIT_FAILURE;
    }
    app->Run();
    return EXIT_SUCCESS;
}

}  // namespace XOS::UI::Builder
