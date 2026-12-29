/**
 * @file window-handle.cc
 * @brief Maps portable window options and frame actions to the native desktop backend.
 */

#include "window-handle.h"
#include "dom-node.h"
#include "native-method.h"
#include "../backend/window-options.h"

namespace XOS::UI::Scripter::Detail {
namespace {

/**
 * @brief Resolve a documented enum spelling without accepting arbitrary integers.
 * @param name JavaScript option token.
 * @param values Allowed name and enum pairs.
 * @return Matching native value.
 * @throws std::invalid_argument If the token is unknown.
 */
template <class T>
T Token(std::string_view name, std::initializer_list<std::pair<std::string_view, T>> values) {
    for (auto [key, value] : values) {
        if (name == key) {
            return value;
        }
    }
    throw std::invalid_argument("Unknown window option value: " + std::string(name));
}

/**
 * @brief Resolve work-area alignment at creation or during a later placement request.
 * @param name Lower camel case anchor name.
 * @return Native work-area anchor.
 */
WindowAnchor Anchor(std::string_view name) {
    using A = WindowAnchor;
    return Token<A>(
        name,
        {
            {    "topLeft",     A::TOP_LEFT},
            {        "top",          A::TOP},
            {   "topRight",    A::TOP_RIGHT},
            {       "left",         A::LEFT},
            {     "center",       A::CENTER},
            {      "right",        A::RIGHT},
            { "bottomLeft",  A::BOTTOM_LEFT},
            {     "bottom",       A::BOTTOM},
            {"bottomRight", A::BOTTOM_RIGHT}
    });
}

/**
 * @brief Resolve the same command vocabulary for policy queries and dispatch.
 * @param name Lower camel case window command.
 * @return Native frame action.
 */
WindowFrameAction Action(std::string_view name) {
    using A = WindowFrameAction;
    return Token<A>(
        name,
        {
            {         "close",           A::CLOSE},
            {      "minimize",        A::MINIMIZE},
            {      "maximize",        A::MAXIMIZE},
            {       "restore",         A::RESTORE},
            {    "bringToTop",    A::BRING_TO_TOP},
            {      "activate",        A::ACTIVATE},
            {          "hide",            A::HIDE},
            {"toggleMaximize", A::TOGGLE_MAXIMIZE}
    });
}

/**
 * @brief Convert portable creation options before touching the current document.
 * @param args Content and optional plain settings object.
 * @return Fully validated options for the host.
 * @throws std::invalid_argument For unsupported settings or invalid bounds.
 */
WindowOptions Options(const Arguments& args) {
    WindowOptions options{.title_ = "XOS UI", .width_ = 640, .height_ = 420};
    const auto    settings = args.Get<std::optional<Value>>(1);
    if (!settings) {
        return options;
    }
    if (!settings->IsObject()) {
        throw std::invalid_argument("Expected window options");
    }

    /*
     * Reject typos rather than silently creating a window with different permissions.
     */
    std::optional<WindowRole> role;
    for (const auto& entry : settings->GetMembers()) {
        const auto& key   = entry.key_;
        const auto& value = entry.value_;
        using Interpreter::FromValue;
        if (key == "title") {
            options.title_ = FromValue<std::string>(value);
        } else if (key == "width") {
            options.width_ = FromValue<int>(value);
        } else if (key == "height") {
            options.height_ = FromValue<int>(value);
        } else if (key == "minWidth") {
            options.min_width_ = FromValue<int>(value);
        } else if (key == "maxWidth") {
            options.max_width_ = FromValue<int>(value);
        } else if (key == "minHeight") {
            options.min_height_ = FromValue<int>(value);
        } else if (key == "maxHeight") {
            options.max_height_ = FromValue<int>(value);
        } else if (key == "titlebarButtonCenter") {
            options.titlebar_button_center_ = FromValue<float>(value);
        } else if (key == "resizable") {
            options.resizable_ = FromValue<bool>(value);
        } else if (key == "vsync") {
            options.vsync_ = FromValue<bool>(value);
        } else if (key == "borderless") {
            options.borderless_ = FromValue<bool>(value);
        } else if (key == "layered") {
            options.layered_ = FromValue<bool>(value);
        } else if (key == "role" || key == "toolWindow") {
            /*
             * Reject conflicting aliases independently of property iteration order.
             */
            using R              = WindowRole;
            const auto requested = key == "role"
                                       ? Token<R>(
                                             FromValue<std::string>(value),
                                             {
                                                 {"normal", R::NORMAL},
                                                 {  "tool",   R::TOOL}
            })
                                       : (FromValue<bool>(value) ? R::TOOL : R::NORMAL);
            if (role && *role != requested) {
                throw std::invalid_argument("Conflicting role and toolWindow options");
            }
            role = requested;
            options.SetRole(requested);
        } else if (key == "alwaysOnTop") {
            options.always_on_top_ = FromValue<bool>(value);
        } else if (key == "draggable") {
            options.draggable_ = FromValue<bool>(value);
        } else if (key == "closable") {
            options.closable_ = FromValue<bool>(value);
        } else if (key == "minimizable") {
            options.minimizable_ = FromValue<bool>(value);
        } else if (key == "maximizable") {
            options.maximizable_ = FromValue<bool>(value);
        } else if (key == "focusable") {
            options.focusable_ = FromValue<bool>(value);
        } else if (key == "customTitleBar") {
            options.custom_title_bar_ = FromValue<bool>(value);
        } else if (key == "extendContentIntoTitlebar") {
            options.extend_content_into_titlebar_ = FromValue<bool>(value);
        } else if (key == "hideTitlebarButtons") {
            options.hide_titlebar_buttons_ = FromValue<bool>(value);
        } else if (key == "showInBackground") {
            options.show_in_background_ = FromValue<bool>(value);
        } else if (key == "anchor") {
            options.anchor_ = Anchor(FromValue<std::string>(value));
        } else if (key == "backdrop") {
            const auto role = ParseWindowBackdrop(FromValue<std::string>(value));
            if (!role) {
                throw std::invalid_argument("Invalid window backdrop");
            }
            options.backdrop_ = *role;
        } else if (key == "renderMode") {
            options.render_mode_ = Token<RenderMode>(
                FromValue<std::string>(value),
                {
                    {"cpu", RenderMode::CPU},
                    {"gpu", RenderMode::GPU}
            });
        } else if (key == "win32Gpu") {
            using G            = Win32GpuBackend;
            options.win32_gpu_ = Token<G>(
                FromValue<std::string>(value),
                {
                    {        "d3d",          G::D3D},
                    {       "dx12",          G::D3D},
                    {     "vulkan",       G::VULKAN},
                    {   "angleD3d",    G::ANGLE_D3D},
                    {"angleVulkan", G::ANGLE_VULKAN}
            });
        } else {
            throw std::invalid_argument("Unknown window option: " + std::string(key));
        }
    }
    const auto valid = [](int size, int low, int high) {
        return size > 0 && low >= 0 && high >= 0 && (!high || high >= low);
    };
    if (!valid(options.width_, options.min_width_, options.max_width_) ||
        !valid(options.height_, options.min_height_, options.max_height_)) {
        throw std::invalid_argument("Invalid window size limits");
    }
    return options;
}

/**
 * @brief Open one desktop window and keep old wrappers invalid after replacement.
 * @param weak Weak session reference captured by registered entry points.
 * @param args XML or component and optional window settings.
 * @return Wrapper of the attached document.
 * @throws std::exception On invalid content, a second window or platform failure.
 */
NodeRef Open(const WeakContext& weak, const Arguments& args) {
    auto owner = Lock(weak);
    if (!args.Size() || args.Size() > 2 || !owner->app_ || owner->host_) {
        throw std::invalid_argument("Expected an application, no open window and content");
    }
    const auto options = Options(args);
    const auto node =
        args.IsString(0) ? owner->FromXml(args.Get<std::string_view>(0)) : args.Get<NodeRef>(0);
    auto view        = owner->Resolve(node);
    auto handle      = std::make_shared<WindowHandle>();
    handle->context_ = weak;

    /*
     * Reject nested opens from option getters or user-defined component constructors.
     */
    if (owner->host_) {
        throw std::invalid_argument("A window is already open");
    }
    auto host = ElementHost::OpenWindow(*owner->app_, options, view, [weak] {
        if (auto session = weak.lock()) {
            session->ReleaseTree(session->root_);
            session->root_.reset();
            session->window_.reset();
            session->host_.reset();
        }
    });
    if (!host) {
        throw std::runtime_error("Could not open UI window");
    }
    if (owner->root_ != view) {
        owner->ReleaseTree(owner->root_);
    }
    owner->root_   = view;
    owner->host_   = std::move(host);
    owner->window_ = std::move(handle);

    /*
     * Resolve the current root at dispatch so remounting never keeps a retired tree alive.
     */
    auto window = owner->host_->GetWindow();
    window->SetCloseHandler([weak] {
        auto session = weak.lock();
        auto root    = session && session->active_ ? session->root_ : nullptr;
        return !root || root->EmitEvent("window-close-request");
    });
    window->SetPointerHandler([weak](Window::PointerPhase phase, const PointerEvent& event) {
        if (phase == Window::PointerPhase::INPUT) {
            return;
        }
        auto session = weak.lock();
        auto root    = session && session->active_ ? session->root_ : nullptr;
        if (root) {
            root->EmitEvent(
                phase == Window::PointerPhase::ENTER ? "window-enter" : "window-leave", event);
        }
    });
    return node;
}

}

/**
 * @brief Resolve only the host that issued this object.
 * @return Strong reference for the current call.
 */
std::shared_ptr<Window> WindowHandle::Require() const {
    auto owner = Lock(context_);
    auto window =
        owner->window_.get() == this && owner->host_ ? owner->host_->GetWindow() : nullptr;
    if (!window || window->IsClosed()) {
        throw std::runtime_error("UI window closed");
    }
    return window;
}

/**
 * @brief Check both native closure and script session retirement.
 * @return True for an expired session or obsolete handle.
 */
bool WindowHandle::IsClosed() const {
    auto owner  = context_.lock();
    auto window = owner && owner->active_ && owner->window_.get() == this && owner->host_
                      ? owner->host_->GetWindow()
                      : nullptr;
    return !window || window->IsClosed();
}

/**
 * @brief Get the root currently attached to this window.
 * @return Existing native wrapper if still reachable.
 */
NodeRef WindowHandle::Root() const {
    static_cast<void>(Require());
    auto owner = Lock(context_);
    return owner->Wrap(owner->root_);
}

/**
 * @brief Snapshot current logical and physical dimensions.
 * @return Numeric metrics and drawable state.
 */
Value WindowHandle::Metrics() const {
    const auto metrics = Require()->GetMetrics();
    return Value::Object({
        { "pixelWidth",       metrics.pixel_width_},
        {"pixelHeight",      metrics.pixel_height_},
        {      "width",  metrics.GetLogicalWidth()},
        {     "height", metrics.GetLogicalHeight()},
        {      "scale",             metrics.scale_},
        {  "refreshHz",        metrics.refresh_hz_},
        {   "drawable",       metrics.IsDrawable()}
    });
}

/**
 * @brief Position the window within the selected work area.
 * @param anchor Named desktop location.
 * @return Native placement result.
 */
bool WindowHandle::Place(std::string_view anchor) {
    return Require()->Place(Anchor(anchor));
}

/**
 * @brief Query the caption policy.
 * @param action Named action.
 * @return True if allowed by the window flags.
 */
bool WindowHandle::Allows(std::string_view action) const {
    return Require()->AllowsFrameAction(Action(action));
}

/**
 * @brief Dispatch through the native caption policy.
 * @param action Named action.
 * @return True if accepted.
 */
bool WindowHandle::Perform(std::string_view action) {
    return Require()->PerformFrameAction(Action(action));
}

/**
 * @brief Inspect the requested transport.
 * @return Lowercase rendering preference.
 */
std::string WindowHandle::RenderModeName() const {
    return Require()->GetRequestedRenderMode() == RenderMode::GPU ? "gpu" : "cpu";
}

/**
 * @brief Query the native role independently of window activation.
 * @return Lowercase desktop role name.
 */
std::string WindowHandle::RoleName() const {
    return Require()->GetRole() == WindowRole::TOOL ? "tool" : "normal";
}

/**
 * @brief Register native methods and both content-first and window-first entry points.
 * @param js Destination engine.
 * @param api UI namespace.
 * @param context Weak registry for the lifetime of the script.
 */
void BindWindows(Engine& js, Interpreter::Object& api, WeakContext context) {
    using W = WindowHandle;
    js.BindClass(
        "Window",
        []() -> WindowRef {
            throw std::invalid_argument("Use UI.OpenWindow");
    },
        {
            {"root", &W::Root, nullptr},
            {"IsClosed", &W::IsClosed},
            {"GetMetrics", &W::Metrics},
            {"Place", &W::Place},
            {"AllowsFrameAction", &W::Allows},
            {"PerformFrameAction", &W::Perform},
            {"GetRequestedRenderMode", &W::RenderModeName},
            {"GetRole", &W::RoleName},
            {"SetTitle", kNative<W, &Window::SetTitle>},
            {"SetClientSize", kNative<W, &Window::SetClientSize>},
            {"SetDesktopPosition", kNative<W, &Window::SetDesktopPosition>},
            {"Maximize", kNative<W, &Window::Maximize>},
            {"Minimize", kNative<W, &Window::Minimize>},
            {"Restore", kNative<W, &Window::Restore>},
            {"BringToTop", kNative<W, &Window::BringToTop>},
            {"SetAlwaysOnTop", kNative<W, &Window::SetAlwaysOnTop>},
            {"BeginMove", kNative<W, &Window::BeginMove>},
            {"RequestClose", kNative<W, &Window::RequestClose>},
            {"IsWindowMaximized", kNative<W, &Window::IsWindowMaximized>},
            {"HasCaptionButtons", kNative<W, &Window::HasCaptionButtons>},
            {"IsFocusable", kNative<W, &Window::IsFocusable>},
            {"IsPointerInside", kNative<W, &Window::IsPointerInside>},
            {"HasNativeKeyboardFocus", kNative<W, &Window::HasNativeKeyboardFocus>},
            {"IsInputBlocked", kNative<W, &Window::IsInputBlocked>},
            {"IsModal", kNative<W, &Window::IsModal>},
            {"HasVSync", kNative<W, &Window::HasVSync>},
            {"SetVSyncEnabled", kNative<W, &Window::SetVSyncEnabled>},
            {"IsVSyncEnabled", kNative<W, &Window::IsVSyncEnabled>},
            {"RequestFrame", kNative<W, &Window::RequestFrame>},
            {"RequestAnimationFrame", kNative<W, &Window::RequestAnimationFrame>},
            {"ReleaseTileCaches", kNative<W, &Window::ReleaseTileCaches>},
        },
        &api);
    api.Bind("OpenWindow", [context](const Arguments& args) {
        auto owner = Lock(context);
        Open(context, args);
        return owner->window_;
    });
    api.Bind("GetWindow", [context] { return Lock(context)->window_; });
    api.Bind("Close", [context](const Arguments&) {
        auto owner  = Lock(context);
        auto window = owner->host_ ? owner->host_->GetWindow() : nullptr;
        return window && window->RequestClose();
    });
}
}
