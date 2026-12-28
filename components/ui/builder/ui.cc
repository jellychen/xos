/**
 * @file ui.cc
 * @brief One native window lifecycle for all declarative sources.
 */
#include "../ui.h"
#include "view-factory.h"
#if !defined(XOS_UI_DISABLE_VIEW_CANVAS)
#include "view/controller/basic/canvas.h"
#endif

#include <cstdio>
#include <cstdlib>
#include <utility>

namespace XOS::UI::Builder {

#if !defined(XOS_UI_DISABLE_VIEW_CANVAS)
LayoutNode Canvas(std::function<void(SkCanvas&, const SkRect&)> draw) {
    return View("CanvasView").OnCreate<CanvasView>([draw = std::move(draw)](CanvasView& canvas) {
        canvas.SetDrawHandler(draw);
    });
}
#endif

Window::Window(std::string_view title, int width, int height) {
    window_.title_ = title;
    window_.width_ = width;
    window_.height_ = height;
}

Window::Window(WindowOptions options) : window_(std::move(options)) {}

Window& Window::Content(LayoutNode root) {
    source_ = std::move(root);
    return *this;
}

Window& Window::Xml(std::string_view xml) {
    std::string error;
    if (auto parsed = ParseLayoutXml(xml, error)) {
        source_ = std::move(*parsed);
    } else {
        source_ = InvalidXml{std::move(error)};
    }
    return *this;
}

Window& Window::File(std::filesystem::path path) {
    source_ = std::move(path);
    return *this;
}

Window& Window::Renderer(RenderMode mode) {
    window_.render_mode_ = mode;
    return *this;
}

Window& Window::Glass(WindowBackdrop role) {
    window_.backdrop_ = role;
    override_backdrop_ = true;
    return *this;
}

Window& Window::CustomTitleBar(bool custom) {
    window_.custom_title_bar_ = custom;
    return *this;
}

Window& Window::Options(LayoutOptions options) {
    options_ = std::move(options);
    return *this;
}

Window& Window::Action(std::string_view name, LayoutAction handler) {
    actions_.insert_or_assign(std::string(name), std::move(handler));
    return *this;
}

Window& Window::Action(std::string_view name, std::function<void()> handler) {
    if (!handler) return Action(name, LayoutAction{});
    return Action(name, [call = std::move(handler)](ViewEvent&) { call(); });
}

std::shared_ptr<Element> Window::Build(std::string& error) const {
    auto options = options_;
    LayoutComponents components;
    if (!components_.empty()) {
        if (options.components_) {
            components = components_;
            components.insert(options.components_->begin(), options.components_->end());
            options.components_ = &components;
        } else options.components_ = &components_;
    }
    std::optional<ViewFactory> factory;
    if (!constructors_.empty()) {
        if (options.factory_) factory.emplace(*options.factory_);
        else factory.emplace();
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

std::shared_ptr<ElementHost> Window::Open(Application& app, std::string& error) const {
    auto root = Build(error);
    if (!root) return {};
    auto host = ElementHost::OpenWindow(app, window_, std::move(root));
    if (!host) {
        error = "could not open the native window";
        return {};
    }
    if (pointer_handler_) host->GetWindow()->SetPointerHandler(pointer_handler_);
    if (options_.theme_session_) host->SetThemeSession(options_.theme_session_);
    if (options_.bindings_) host->SetBindings(options_.bindings_);
    return host;
}

int Window::Show() const {
    auto app = Application::Create();
    std::string error;
    const auto host = app ? Open(*app, error) : nullptr;
    if (!host) {
        std::fprintf(stderr, "UI window: %s\n", app ? error.c_str() : "desktop unavailable");
        return EXIT_FAILURE;
    }
    app->Run();
    return EXIT_SUCCESS;
}

}
