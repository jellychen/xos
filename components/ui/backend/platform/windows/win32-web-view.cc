/**
 * @file win32-web-view.cc
 * @brief Hosts WebView2 in HWND and DirectComposition viewports.
 */

#include "win32-window.h"

#if defined(NXR_UI_WEBVIEW2)
#include "webview2-callback.h"
#include "win32-composition.h"
#include "../../pointer-event.h"
#include "../../unicode.h"
#include "include/core/SkImage.h"

#include <WebView2.h>
#include <wrl/client.h>

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <filesystem>
#endif

namespace XOS::UI::Detail {

#if defined(NXR_UI_WEBVIEW2)
using Microsoft::WRL::ComPtr;

namespace {

/**
 * @brief Balance WebView2's STA initialization once per hosting UI thread.
 */
struct BrowserApartment {
    /**
     * @brief Release the thread's initialization reference after its browser hosts are gone.
     */
    ~BrowserApartment() {
        if (SUCCEEDED(status_)) {
            CoUninitialize();
        }
    }

    /**
     * @brief STA initialization result, including rejection on an existing MTA thread.
     */
    HRESULT status_ = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
};

/**
 * @brief Place browser state in a writable, application-specific profile.
 * @return Profile path, or empty if the process has no usable local application-data path.
 */
std::filesystem::path GetBrowserProfile() {
    std::array<wchar_t, 32768> local{};
    std::array<wchar_t, 32768> executable{};
    const auto length = GetEnvironmentVariableW(L"LOCALAPPDATA", local.data(), local.size());
    const auto name   = GetModuleFileNameW(nullptr, executable.data(), executable.size());
    if (!length || length >= local.size() || !name || name >= executable.size()) {
        return {};
    }
    return std::filesystem::path(local.data()) / L"NXR" /
           std::filesystem::path(executable.data()).stem() / L"WebView2";
}

/**
 * @brief Convert a logical coordinate to an integer supported by the child HWND APIs.
 * @param value Coordinate in pixels.
 * @return Rounded pixel with headroom for computing dimensions and offsets.
 */
LONG RoundPixel(float value) noexcept {
    constexpr float kLimit = 536870912.f;
    return std::lround(std::clamp(value, -kLimit, kLimit));
}

/**
 * @brief Convert independently rounded edges at the host's physical pixel scale.
 * @param rect Logical window-local rectangle.
 * @param scale Physical pixels per logical pixel.
 * @return Physical client rectangle.
 */
RECT ToPixels(const SkRect& rect, float scale) noexcept {
    return {
        RoundPixel(rect.left() * scale),
        RoundPixel(rect.top() * scale),
        RoundPixel(rect.right() * scale),
        RoundPixel(rect.bottom() * scale)};
}

/**
 * @brief Convert a string allocated by WebView2 to UTF-8, then release it.
 * @param value Owned native string, or null.
 * @return UTF-8 string value.
 */
std::string TakeNativeString(wchar_t* value) {
    const std::unique_ptr<wchar_t, decltype(&CoTaskMemFree)> owned(value, CoTaskMemFree);
    if (!owned) {
        return {};
    }
    const std::wstring_view wide(owned.get());
    return ToUtf8(std::u16string(wide.begin(), wide.end()));
}

/**
 * @brief Owns a clipped WebView2 viewport and rejects callbacks after detachment.
 */
class Win32WebView final : public NativeWebView, public std::enable_shared_from_this<Win32WebView> {
public:

    /**
     * @brief Use a composition visual for a layered window or a native child otherwise.
     * @param parent Win32 window hosting Skia and the browser.
     * @param composition Optional visual tree shared by the layered window's browsers.
     * @param ready Notification when the runtime initializes or fails.
     */
    Win32WebView(HWND parent, std::shared_ptr<Win32Composition> composition, ReadyCallback ready)
        : parent_(parent), composition_(std::move(composition)), ready_(std::move(ready)) {
        if (composition_) {
            return;
        }
        clip_ = CreateWindowExW(
            0,
            L"STATIC",
            L"",
            WS_CHILD | WS_CLIPCHILDREN | WS_CLIPSIBLINGS,
            0,
            0,
            0,
            0,
            parent,
            nullptr,
            GetModuleHandleW(nullptr),
            nullptr);
    }

    /**
     * @brief Close WebView2 before destroying its HWND.
     */
    ~Win32WebView() override {
        if (web_ && start_token_) {
            web_->remove_NavigationStarting(*start_token_);
        }
        if (web_ && finish_token_) {
            web_->remove_NavigationCompleted(*finish_token_);
        }
        if (composition_controller_) {
            if (cursor_token_) {
                composition_controller_->remove_CursorChanged(*cursor_token_);
            }
            composition_controller_->put_RootVisualTarget(nullptr);
        }
        if (viewport_visual_) {
            composition_->Remove(viewport_visual_.Get());
        }
        if (controller_) {
            controller_->Close();
        }
        if (clip_) {
            DestroyWindow(clip_);
        }
    }

    /**
     * @brief Start asynchronous browser initialization using the shipped loader DLL.
     * @return True when the registered completion callback will receive a result.
     */
    bool Start() {
        static thread_local BrowserApartment apartment;
        using CreateEnvironment = decltype(&CreateCoreWebView2EnvironmentWithOptions);

        /*
         * The loader must remain alive while any asynchronous browser callbacks are outstanding.
         */
        static const auto module = LoadLibraryExW(
            L"WebView2Loader.dll",
            nullptr,
            LOAD_LIBRARY_SEARCH_APPLICATION_DIR | LOAD_LIBRARY_SEARCH_SYSTEM32);
        static const auto create = module ? std::bit_cast<CreateEnvironment>(GetProcAddress(
                                                module, "CreateCoreWebView2EnvironmentWithOptions"))
                                          : nullptr;
        if ((!clip_ && !composition_) || !create || FAILED(apartment.status_)) {
            return false;
        }
        if (composition_ && !composition_->Append(viewport_visual_, visual_, opacity_effect_)) {
            return false;
        }
        const auto profile = GetBrowserProfile();
        if (profile.empty()) {
            return false;
        }
        auto complete = [weak = weak_from_this()](
                            HRESULT status, ICoreWebView2Environment* environment) {
            if (const auto browser = weak.lock()) {
                browser->CreateController(status, environment);
            }
        };
        using Handler = ICoreWebView2CreateCoreWebView2EnvironmentCompletedHandler;
        ComPtr<Handler> callback;

        /*
         * Use the interface UUID directly so the loader remains a runtime-only dependency.
         */
        callback.Attach(new WebView2Callback<Handler, ICoreWebView2Environment, decltype(complete)>(
            __uuidof(Handler), std::move(complete)));
        return SUCCEEDED(create(nullptr, profile.c_str(), nullptr, callback.Get()));
    }

    /**
     * @brief Size the browser in physical pixels and clip it without shrinking the document.
     * @param bounds Complete document viewport in logical pixels.
     * @param clip Visible part of that viewport in logical pixels.
     * @param scale Current window pixel scale.
     */
    void Place(const SkRect& bounds, const SkRect& clip, float scale) override {
        /*
         * A stationary parent and unchanged pixel bounds can still have a new DPI.
         * Keep WebView2's own user zoom and let the controller re-evaluate its monitor.
         */
        if (host_scale_ != scale) {
            host_scale_ = scale;
            screen_.reset();
            controller_bounds_ = {};
        }
        auto outer = ToPixels(clip, scale);
        if (visual_) {
            if (overlay_ && overlay_scale_ != scale) {
                const D2D_MATRIX_3X2_F transform{
                    overlay_ratio_.width() * scale,
                    0,
                    0,
                    overlay_ratio_.height() * scale,
                    overlay_origin_.x() * scale,
                    overlay_origin_.y() * scale};
                if (SUCCEEDED(overlay_->SetTransform(transform)) && composition_->Commit()) {
                    overlay_scale_ = scale;
                }
            }
            PlaceVisual(ToPixels(bounds, scale), outer);
            return;
        }
        const bool visible = !IsRectEmpty(&outer);
        if (!visible) {
            if (visible_) {
                ShowWindow(clip_, SW_HIDE);
                visible_ = false;
            }
            ApplyVisibility(false);
            return;
        }

        auto viewport = ToPixels(bounds, scale);
        OffsetRect(&viewport, -outer.left, -outer.top);
        if (!EqualRect(&outer, &outer_)) {
            const int  width  = outer.right - outer.left;
            const int  height = outer.bottom - outer.top;
            const bool resize =
                width != outer_.right - outer_.left || height != outer_.bottom - outer_.top;
            if (!SetWindowPos(
                    clip_,
                    nullptr,
                    outer.left,
                    outer.top,
                    width,
                    height,
                    SWP_NOACTIVATE | SWP_NOZORDER | (resize ? SWP_NOCOPYBITS : 0))) {
                return;
            }
            outer_ = outer;
        }
        if (!ApplyBounds(viewport) || !ApplyVisibility(true)) {
            return;
        }
        viewport_ = viewport;
        if (!visible_) {
            ShowWindow(clip_, SW_SHOWNA);
            visible_ = true;
        }
        UpdateScreenPosition(clip_);
    }

    /**
     * @brief Load or queue the latest URL or HTML until the controller is ready.
     * @param content UTF-8 URL or literal HTML.
     * @param html True for a literal document.
     */
    void Navigate(std::string_view content, bool html) override {
        content_ = ToUtf16(content);
        html_    = html;
        if (web_) {
            LoadDocument();
        } else {
            document_pending_ = true;
        }
    }

    /**
     * @brief Apply an override now or keep it until the controller becomes ready.
     * @param value UTF-8 user agent, empty for the original identity.
     * @return True if the value was accepted.
     */
    bool SetUserAgent(std::string_view value) override {
        const auto desired = ToUtf16(value);
        if (web_ && !ApplyUserAgent(desired)) {
            return false;
        }
        user_agent_ = desired;
        return true;
    }

    /**
     * @brief Delegate an explicit command to WebView2.
     * @param command Portable browser operation.
     * @return True when the initialized runtime accepted the operation.
     */
    bool Perform(Command command) override {
        if (!web_) {
            if (command == Command::STOP) {
                return std::exchange(document_pending_, false);
            }
            return false;
        }
        BOOL enabled = FALSE;
        switch (command) {
        case Command::RELOAD:

            /*
             * Inline HTML has no network request for WebView2 to replay.
             */
            return html_ && GetSource() == "about:blank" ? LoadDocument()
                                                         : SUCCEEDED(web_->Reload());
        case Command::STOP: return SUCCEEDED(web_->Stop());
        case Command::BACK:
            return SUCCEEDED(web_->get_CanGoBack(&enabled)) && enabled && SUCCEEDED(web_->GoBack());
        case Command::FORWARD:
            return SUCCEEDED(web_->get_CanGoForward(&enabled)) && enabled &&
                   SUCCEEDED(web_->GoForward());
        }
        return false;
    }

    /**
     * @brief Read the document and history state into an owned portable value.
     * @return Current WebView2 state, or empty before initialization.
     */
    WebNavigationState GetNavigationState() const override {
        if (!web_) {
            return {};
        }
        WebNavigationState state;
        state.url_   = GetSource();
        LPWSTR title = nullptr;
        web_->get_DocumentTitle(&title);
        state.title_ = TakeNativeString(title);
        BOOL back    = FALSE;
        BOOL forward = FALSE;
        web_->get_CanGoBack(&back);
        web_->get_CanGoForward(&forward);
        state.can_go_back_    = back != FALSE;
        state.can_go_forward_ = forward != FALSE;
        state.loading_        = loading_id_.has_value();
        return state;
    }

    /**
     * @brief Replace the callbacks backing the native navigation subscriptions.
     * @param policy Portable navigation authorization callback.
     * @param observer Portable lifecycle callback.
     */
    void SetNavigationCallbacks(NavigationPolicy policy, NavigationObserver observer) override {
        policy_   = std::move(policy);
        observer_ = std::move(observer);
    }

    /**
     * @brief Evaluate JavaScript with WebView2's JSON result convention.
     * @param script UTF-8 code supplied by the application.
     * @param callback Asynchronous result receiver.
     * @return True when the browser accepted the request.
     */
    bool EvaluateJavaScript(std::string_view script, ScriptCallback callback) override {
        if (!web_) {
            return false;
        }
        const auto               utf16 = ToUtf16(script);
        const std::wstring       source(utf16.begin(), utf16.end());
        ComPtr<ICoreWebView2_21> extended;
        if (SUCCEEDED(web_->QueryInterface(
                __uuidof(ICoreWebView2_21), reinterpret_cast<void**>(extended.GetAddressOf())))) {
            auto complete = [notify = std::move(callback)](
                                HRESULT status, ICoreWebView2ExecuteScriptResult* result) {
                BOOL succeeded = FALSE;
                if (SUCCEEDED(status) && result && SUCCEEDED(result->get_Succeeded(&succeeded))) {
                    LPWSTR text = nullptr;
                    if (succeeded && SUCCEEDED(result->get_ResultAsJson(&text)) && text) {
                        notify(TakeNativeString(text), {});
                        return;
                    }
                    CoTaskMemFree(text);
                    ComPtr<ICoreWebView2ScriptException> exception;
                    if (!succeeded && SUCCEEDED(result->get_Exception(exception.GetAddressOf())) &&
                        exception) {
                        LPWSTR message = nullptr;
                        exception->get_Message(&message);
                        notify(std::nullopt, TakeNativeString(message));
                        return;
                    }
                }
                notify(std::nullopt, "WebView2 JavaScript evaluation failed");
            };
            using Handler = ICoreWebView2ExecuteScriptWithResultCompletedHandler;
            ComPtr<Handler> nativeCallback;
            nativeCallback.Attach(
                new WebView2Callback<Handler, ICoreWebView2ExecuteScriptResult, decltype(complete)>(
                    __uuidof(Handler), std::move(complete)));
            return SUCCEEDED(
                extended->ExecuteScriptWithResult(source.c_str(), nativeCallback.Get()));
        }
        auto complete = [notify = std::move(callback)](HRESULT result, LPCWSTR json) {
            if (FAILED(result) || !json) {
                notify(std::nullopt, "WebView2 JavaScript evaluation failed");
                return;
            }
            const std::wstring_view value(json);
            notify(ToUtf8(std::u16string(value.begin(), value.end())), {});
        };
        using Handler = ICoreWebView2ExecuteScriptCompletedHandler;
        ComPtr<Handler> nativeCallback;
        nativeCallback.Attach(new WebView2Callback<Handler, const wchar_t, decltype(complete)>(
            __uuidof(Handler), std::move(complete)));
        return SUCCEEDED(web_->ExecuteScript(source.c_str(), nativeCallback.Get()));
    }

    /**
     * @brief Enter native WebView2 keyboard handling.
     */
    void Focus() override {
        if (GetWindowLongPtrW(parent_, GWL_EXSTYLE) & WS_EX_NOACTIVATE) {
            return;
        }
        if (controller_ && visible_ && enabled_ && (!visual_ || GetCapture() != parent_)) {
            controller_->MoveFocus(COREWEBVIEW2_MOVE_FOCUS_REASON_PROGRAMMATIC);
        }
    }

    /**
     * @brief Retain the browser document while enabling or disabling native input.
     * @param enabled True when the browser may receive user input.
     */
    void SetInputEnabled(bool enabled) override {
        if (enabled_ == enabled) {
            return;
        }
        enabled_ = enabled;
        if (clip_) {
            EnableWindow(clip_, enabled ? TRUE : FALSE);
        } else if (!enabled) {
            LeavePointer();
            Blur();
        }
    }

    /**
     * @brief Restore host keyboard focus when leaving a visually hosted browser.
     */
    void Blur() override {
        if (!visual_) {
            return;
        }
        if (std::exchange(pressed_, false) && composition_controller_) {
            composition_controller_->SendMouseInput(
                COREWEBVIEW2_MOUSE_EVENT_KIND_LEFT_BUTTON_UP,
                COREWEBVIEW2_MOUSE_EVENT_VIRTUAL_KEYS_NONE,
                0,
                {-1, -1});
        }
        if (!(GetWindowLongPtrW(parent_, GWL_EXSTYLE) & WS_EX_NOACTIVATE) &&
            IsChild(parent_, GetFocus())) {
            ::SetFocus(parent_);
        }
    }

    /**
     * @brief Apply element and ancestor opacity to the layered browser visual.
     * @param opacity Effective alpha in the range from zero to one.
     */
    void SetOpacity(float opacity) override {
        if (opacity_effect_ && opacity_ != opacity &&
            SUCCEEDED(opacity_effect_->SetOpacity(opacity)) && composition_->Commit()) {
            opacity_ = opacity;
        }
    }

    /**
     * @brief Update the foreground.
     * @param image Image available to the renderer.
     * @param bounds Rectangle delimiting the operation.
     */
    void SetForeground(const SkImage* image, const SkRect& bounds) override {
        if (!viewport_visual_) {
            return;
        }
        if (overlay_) {
            viewport_visual_->RemoveVisual(overlay_.Get());
            overlay_.Reset();
        }
        if (image && bounds.isFinite() && !bounds.isEmpty()) {
            auto next = composition_->MakeOverlay(*image);
            if (next && SUCCEEDED(viewport_visual_->AddVisual(next.Get(), TRUE, visual_.Get()))) {
                overlay_        = std::move(next);
                overlay_origin_ = {bounds.left(), bounds.top()};
                overlay_ratio_  = {
                    bounds.width() / image->width(), bounds.height() / image->height()};
                overlay_scale_ = 0;
                return;
            }
        }
        static_cast<void>(composition_->Commit());
    }

    /**
     * @brief Pass a routed pointer, context-menu gesture or wheel event to WebView2.
     * @param event Logical input relative to the element.
     * @param viewport Untransformed Yoga size in logical pixels.
     * @return True if WebView2 accepted the event.
     */
    bool HandlePointer(const PointerEvent& event, SkSize viewport) override {
        if (!composition_controller_ || !enabled_ || !visible_ || viewport.isEmpty()) {
            return false;
        }
        POINT point{
            RoundPixel(event.x_ * viewport_.right / viewport.width()),
            RoundPixel(event.y_ * viewport_.bottom / viewport.height())};
        auto keys = pressed_ ? COREWEBVIEW2_MOUSE_EVENT_VIRTUAL_KEYS_LEFT_BUTTON
                             : COREWEBVIEW2_MOUSE_EVENT_VIRTUAL_KEYS_NONE;
        if (GetKeyState(VK_SHIFT) < 0) {
            keys |= COREWEBVIEW2_MOUSE_EVENT_VIRTUAL_KEYS_SHIFT;
        }
        if (GetKeyState(VK_CONTROL) < 0) {
            keys |= COREWEBVIEW2_MOUSE_EVENT_VIRTUAL_KEYS_CONTROL;
        }
        UINT32 wheel = 0;
        auto   kind  = COREWEBVIEW2_MOUSE_EVENT_KIND_MOVE;
        switch (event.type_) {
        case PointerEvent::Type::CONTEXT_MENU:

            /*
             * The host receives one WM_CONTEXTMENU gesture instead of a right-button pair.
             */
            return SUCCEEDED(composition_controller_->SendMouseInput(
                       COREWEBVIEW2_MOUSE_EVENT_KIND_RIGHT_BUTTON_DOWN,
                       keys | COREWEBVIEW2_MOUSE_EVENT_VIRTUAL_KEYS_RIGHT_BUTTON,
                       0,
                       point)) &&
                   SUCCEEDED(composition_controller_->SendMouseInput(
                       COREWEBVIEW2_MOUSE_EVENT_KIND_RIGHT_BUTTON_UP, keys, 0, point));
        case PointerEvent::Type::DOWN:
            kind     = COREWEBVIEW2_MOUSE_EVENT_KIND_LEFT_BUTTON_DOWN;
            pressed_ = true;
            keys |= COREWEBVIEW2_MOUSE_EVENT_VIRTUAL_KEYS_LEFT_BUTTON;
            break;
        case PointerEvent::Type::CANCEL: point = {-1, -1}; [[fallthrough]];
        case PointerEvent::Type::UP:
            if (!std::exchange(pressed_, false)) {
                return false;
            }
            kind = COREWEBVIEW2_MOUSE_EVENT_KIND_LEFT_BUTTON_UP;
            keys = static_cast<COREWEBVIEW2_MOUSE_EVENT_VIRTUAL_KEYS>(
                keys & ~COREWEBVIEW2_MOUSE_EVENT_VIRTUAL_KEYS_LEFT_BUTTON);
            break;
        case PointerEvent::Type::MOVE: break;
        case PointerEvent::Type::SCROLL:
            if (!event.scroll_native_units_) {
                return false;
            }
            kind  = event.scroll_x_ != 0 ? COREWEBVIEW2_MOUSE_EVENT_KIND_HORIZONTAL_WHEEL
                                         : COREWEBVIEW2_MOUSE_EVENT_KIND_WHEEL;
            wheel = static_cast<UINT32>(event.scroll_native_units_);
            break;
        }
        hovering_ = PtInRect(&viewport_, point) != FALSE;
        const bool handled =
            SUCCEEDED(composition_controller_->SendMouseInput(kind, keys, wheel, point));
        if (event.type_ == PointerEvent::Type::DOWN && !handled) {
            pressed_ = false;
        } else if (event.type_ == PointerEvent::Type::UP && handled && hovering_) {
            Focus();
        }
        UpdateCursor();
        return handled;
    }

    /**
     * @brief Retire native hover without transferring to another component.
     */
    void LeavePointer() noexcept override {
        if (std::exchange(hovering_, false) && composition_controller_) {
            composition_controller_->SendMouseInput(
                COREWEBVIEW2_MOUSE_EVENT_KIND_LEAVE,
                COREWEBVIEW2_MOUSE_EVENT_VIRTUAL_KEYS_NONE,
                0,
                {});
        }
    }

private:

    /**
     * @brief Cache only the geometry accepted by the asynchronous WebView2 controller.
     * @param bounds Rectangle delimiting the operation.
     * @return True if the operation succeeds.
     */
    bool ApplyBounds(const RECT& bounds) {
        if (controller_ && !EqualRect(&bounds, &controller_bounds_)) {
            if (FAILED(controller_->put_Bounds(bounds))) {
                return false;
            }
            controller_bounds_ = bounds;
        }
        return true;
    }

    /**
     * @brief Retry failed show and hide requests on subsequent placements.
     * @param visible Whether the target should be displayed.
     * @return True if the operation succeeds.
     */
    bool ApplyVisibility(bool visible) {
        if (controller_ && controller_visible_ != visible) {
            if (FAILED(controller_->put_IsVisible(visible))) {
                return false;
            }
            controller_visible_ = visible;
        }
        return true;
    }

    /**
     * @brief Native popup coordinates can change even with unchanged layout.
     * @param parent Parent.
     */
    void UpdateScreenPosition(HWND parent) {
        POINT screen{};
        if (controller_ && ClientToScreen(parent, &screen) &&
            (!screen_ || screen.x != screen_->x || screen.y != screen_->y) &&
            SUCCEEDED(controller_->NotifyParentWindowPositionChanged())) {
            screen_ = screen;
        }
    }

    /**
     * @brief Update the native cursor only while the routed pointer is over this browser.
     */
    void UpdateCursor() noexcept {
        HCURSOR cursor = nullptr;
        if (hovering_ && enabled_ && visible_ &&
            SUCCEEDED(composition_controller_->get_Cursor(&cursor)) && cursor) {
            ::SetCursor(cursor);
        }
    }

    /**
     * @brief Update document size and the window-space clip independently.
     * @param bounds Unclipped viewport in physical host coordinates.
     * @param clip Visible region in physical host coordinates.
     */
    void PlaceVisual(RECT bounds, const RECT& clip) {
        RECT       intersection{};
        const bool visible = IntersectRect(&intersection, &bounds, &clip) != FALSE;
        if (!visible) {
            if (visible_) {
                visible_ = false;
                LeavePointer();
                Blur();
            }

            /*
             * Hiding the browser controller alone leaves its sibling overlay visible.
             */
            if (!IsRectEmpty(&outer_) && SUCCEEDED(viewport_visual_->SetClip(D2D_RECT_F{})) &&
                composition_->Commit()) {
                outer_ = {};
            }
            ApplyVisibility(false);
            return;
        }

        if (!ApplyBounds(bounds)) {
            return;
        }
        if (!EqualRect(&bounds, &position_) || !EqualRect(&intersection, &outer_)) {
            const D2D_RECT_F relative{
                static_cast<float>(intersection.left - bounds.left),
                static_cast<float>(intersection.top - bounds.top),
                static_cast<float>(intersection.right - bounds.left),
                static_cast<float>(intersection.bottom - bounds.top)};
            if (FAILED(viewport_visual_->SetOffsetX(static_cast<float>(bounds.left))) ||
                FAILED(viewport_visual_->SetOffsetY(static_cast<float>(bounds.top))) ||
                FAILED(viewport_visual_->SetClip(relative)) || !composition_->Commit()) {
                return;
            }
            position_ = bounds;
            outer_    = intersection;
            viewport_ = {0, 0, bounds.right - bounds.left, bounds.bottom - bounds.top};
        }
        if (!ApplyVisibility(true)) {
            return;
        }
        visible_ = true;
        UpdateScreenPosition(parent_);
    }

    /**
     * @brief Ask the ready environment to create a browser for the existing child HWND.
     * @param status Asynchronous runtime initialization result.
     * @param environment Borrowed ready browser environment.
     */
    void CreateController(HRESULT status, ICoreWebView2Environment* environment) {
        if (FAILED(status) || !environment) {
            Report(false);
            return;
        }
        if (visual_) {
            CreateVisualController(*environment);
            return;
        }
        auto complete = [weak = weak_from_this()](
                            HRESULT result, ICoreWebView2Controller* controller) {
            if (const auto browser = weak.lock()) {
                browser->SetController(result, controller);
            } else if (controller) {
                controller->Close();
            }
        };
        using Handler = ICoreWebView2CreateCoreWebView2ControllerCompletedHandler;
        ComPtr<Handler> callback;
        callback.Attach(new WebView2Callback<Handler, ICoreWebView2Controller, decltype(complete)>(
            __uuidof(Handler), std::move(complete)));
        if (FAILED(environment->CreateCoreWebView2Controller(clip_, callback.Get()))) {
            Report(false);
        }
    }

    /**
     * @brief Start WebView2's visual hosting controller for a layered HWND.
     * @param environment Ready WebView2 environment.
     */
    void CreateVisualController(ICoreWebView2Environment& environment) {
        ComPtr<ICoreWebView2Environment3> visualEnvironment;
        if (FAILED(environment.QueryInterface(
                __uuidof(ICoreWebView2Environment3),
                reinterpret_cast<void**>(visualEnvironment.GetAddressOf())))) {
            Report(false);
            return;
        }
        auto complete = [weak = weak_from_this()](
                            HRESULT status, ICoreWebView2CompositionController* composition) {
            ComPtr<ICoreWebView2Controller> controller;
            if (composition) {
                composition->QueryInterface(
                    __uuidof(ICoreWebView2Controller),
                    reinterpret_cast<void**>(controller.GetAddressOf()));
            }
            if (const auto browser = weak.lock()) {
                if (SUCCEEDED(status) && controller &&
                    browser->ConnectVisual(*composition, *controller.Get())) {
                    browser->SetController(status, controller.Get());
                    return;
                }
                browser->Report(false);
            }
            if (controller) {
                controller->Close();
            }
        };
        using Handler    = ICoreWebView2CreateCoreWebView2CompositionControllerCompletedHandler;
        using Controller = ICoreWebView2CompositionController;
        ComPtr<Handler> callback;
        callback.Attach(new WebView2Callback<Handler, Controller, decltype(complete)>(
            __uuidof(Handler), std::move(complete)));
        if (FAILED(visualEnvironment->CreateCoreWebView2CompositionController(
                parent_, callback.Get()))) {
            Report(false);
        }
    }

    /**
     * @brief Attach the browser to its visual and enable alpha composition.
     * @param composition Native visual controller.
     * @param controller Base controller from the same browser instance.
     * @return True when WebView2 and DirectComposition accepted the visual.
     */
    bool ConnectVisual(
        ICoreWebView2CompositionController& composition,
        ICoreWebView2Controller&            controller) {
        ComPtr<ICoreWebView2Controller2> background;
        if (FAILED(controller.put_IsVisible(FALSE)) ||
            FAILED(controller.QueryInterface(
                __uuidof(ICoreWebView2Controller2),
                reinterpret_cast<void**>(background.GetAddressOf()))) ||
            FAILED(background->put_DefaultBackgroundColor({0, 0, 0, 0})) ||
            FAILED(composition.put_RootVisualTarget(visual_.Get())) || !composition_->Commit()) {
            return false;
        }
        composition_controller_ = &composition;
        auto update = [weak = weak_from_this()](ICoreWebView2CompositionController*, IUnknown*) {
            if (const auto browser = weak.lock()) {
                browser->UpdateCursor();
            }
        };
        using Handler    = ICoreWebView2CursorChangedEventHandler;
        using Controller = ICoreWebView2CompositionController;
        ComPtr<Handler> callback;
        callback.Attach(new WebView2Callback<Handler, IUnknown, decltype(update), Controller*>(
            __uuidof(Handler), std::move(update)));
        EventRegistrationToken token{};
        if (SUCCEEDED(composition.add_CursorChanged(callback.Get(), &token))) {
            cursor_token_ = token;
        }
        return true;
    }

    /**
     * @brief Bind the new controller to the geometry and document requested during startup.
     * @param status Controller creation result.
     * @param controller Borrowed native controller.
     */
    void SetController(HRESULT status, ICoreWebView2Controller* controller) {
        if (FAILED(status) || !controller ||
            FAILED(controller->get_CoreWebView2(web_.GetAddressOf()))) {
            if (controller) {
                controller->Close();
            }
            Report(false);
            return;
        }
        controller_ = controller;
        ApplyVisibility(visible_ && ApplyBounds(visual_ ? position_ : viewport_));
        ComPtr<ICoreWebView2Settings> settings;
        if (SUCCEEDED(web_->get_Settings(settings.GetAddressOf()))) {
            settings->put_IsWebMessageEnabled(FALSE);
            settings->put_AreHostObjectsAllowed(FALSE);
            settings->QueryInterface(
                __uuidof(ICoreWebView2Settings2),
                reinterpret_cast<void**>(settings_with_ua_.GetAddressOf()));
            if (settings_with_ua_) {
                LPWSTR original = nullptr;
                settings_with_ua_->get_UserAgent(&original);
                const std::unique_ptr<wchar_t, decltype(&CoTaskMemFree)> retained(
                    original, CoTaskMemFree);
                if (retained) {
                    original_user_agent_ = retained.get();
                }
                static_cast<void>(ApplyUserAgent(user_agent_));
            }
        }
        InstallNavigationEvents();
        if (std::exchange(document_pending_, false)) {
            LoadDocument();
        }
        Report(true);
    }

    /**
     * @brief Restore the original UA string or apply the supplied one.
     * @param desired Requested UTF-16 override, or empty for the original value.
     * @return True if the runtime accepted the identity.
     */
    bool ApplyUserAgent(std::u16string_view desired) {
        if (desired.empty() && user_agent_.empty()) {
            return true;
        }
        if (!settings_with_ua_) {
            return false;
        }
        const auto value =
            desired.empty() ? original_user_agent_ : std::wstring(desired.begin(), desired.end());
        return !value.empty() && SUCCEEDED(settings_with_ua_->put_UserAgent(value.c_str()));
    }

    /**
     * @brief Read the committed URL without retaining a COM-allocated buffer.
     * @return Owned UTF-8 URL.
     */
    std::string GetSource() const {
        LPWSTR source = nullptr;
        web_->get_Source(&source);
        return TakeNativeString(source);
    }

    /**
     * @brief Subscribe while this controller is alive using weak browser references.
     */
    void InstallNavigationEvents() {
        auto start = [weak = weak_from_this()](
                         ICoreWebView2*, ICoreWebView2NavigationStartingEventArgs* args) {
            if (const auto browser = weak.lock()) {
                browser->OnNavigationStarting(*args);
            }
        };
        using Start     = ICoreWebView2NavigationStartingEventHandler;
        using StartArgs = ICoreWebView2NavigationStartingEventArgs;
        ComPtr<Start> starting;
        starting.Attach(new WebView2Callback<Start, StartArgs, decltype(start), ICoreWebView2*>(
            __uuidof(Start), std::move(start)));
        EventRegistrationToken token{};
        if (SUCCEEDED(web_->add_NavigationStarting(starting.Get(), &token))) {
            start_token_ = token;
        }

        auto finish = [weak = weak_from_this()](
                          ICoreWebView2*, ICoreWebView2NavigationCompletedEventArgs* args) {
            if (const auto browser = weak.lock()) {
                browser->OnNavigationCompleted(*args);
            }
        };
        using Finish     = ICoreWebView2NavigationCompletedEventHandler;
        using FinishArgs = ICoreWebView2NavigationCompletedEventArgs;
        ComPtr<Finish> completed;
        completed.Attach(new WebView2Callback<Finish, FinishArgs, decltype(finish), ICoreWebView2*>(
            __uuidof(Finish), std::move(finish)));
        if (SUCCEEDED(web_->add_NavigationCompleted(completed.Get(), &token))) {
            finish_token_ = token;
        }
    }

    /**
     * @brief Apply policy to the new destination and track the latest navigation identity.
     * @param args Native policy and navigation information.
     */
    void OnNavigationStarting(ICoreWebView2NavigationStartingEventArgs& args) {
        LPWSTR nativeUri = nullptr;
        args.get_Uri(&nativeUri);
        const auto uri     = TakeNativeString(nativeUri);
        bool       allowed = true;
        try {
            allowed = !policy_ || policy_(uri);
        } catch (...) {
            allowed = false;
        }
        if (!allowed) {
            args.put_Cancel(TRUE);
            return;
        }
        UINT64 id = 0;
        args.get_NavigationId(&id);

        /*
         * Redirects keep the navigation ID. Save the latest destination for failures.
         */
        loading_url_ = uri;
        if (loading_id_ != id) {
            loading_id_ = id;
            if (observer_) {
                observer_(WebNavigationPhase::STARTED, uri, {});
            }
        }
    }

    /**
     * @brief Report the active document's success or native failure.
     * @param args Native completion result and navigation identity.
     */
    void OnNavigationCompleted(ICoreWebView2NavigationCompletedEventArgs& args) {
        UINT64 id = 0;
        args.get_NavigationId(&id);
        if (loading_id_ != id) {
            return;
        }
        loading_id_.reset();
        auto failedUrl = std::exchange(loading_url_, {});
        if (observer_) {
            BOOL success = FALSE;
            args.get_IsSuccess(&success);
            COREWEBVIEW2_WEB_ERROR_STATUS error{};
            if (!success) {
                args.get_WebErrorStatus(&error);
            }
            observer_(
                success ? WebNavigationPhase::FINISHED : WebNavigationPhase::FAILED,
                success ? GetSource() : std::move(failedUrl),
                success ? std::string{} : "WebView2 error " + std::to_string(error));
        }
    }

    /**
     * @brief Navigate the ready browser using its current UTF-16 document.
     * @return True when WebView2 accepted the navigation.
     */
    bool LoadDocument() {
        if (!web_) {
            return false;
        }
        const std::wstring document(content_.begin(), content_.end());
        const auto         result =
            html_ ? web_->NavigateToString(document.c_str()) : web_->Navigate(document.c_str());
        if (FAILED(result) && observer_) {
            try {
                observer_(
                    WebNavigationPhase::FAILED,
                    html_ ? "about:blank" : ToUtf8(content_),
                    "WebView2 refused to start navigation (" + std::to_string(result) + ")");
            } catch (...) {
                /*
                 * Application callbacks must not unwind through startup or scene painting.
                 */
            }
        }
        return SUCCEEDED(result);
    }

    /**
     * @brief Deliver initialization at most once.
     * @param ready True when the controller is ready to use.
     */
    void Report(bool ready) {
        if (auto notify = std::exchange(ready_, {})) {
            notify(ready);
        }
    }

    /**
     * @brief Child window providing rectangular clipping independently of Skia.
     */
    HWND clip_ = nullptr;

    /**
     * @brief Borrowed host window, valid until browser detachment.
     */
    HWND parent_ = nullptr;

    /**
     * @brief Retained composition target for layered visual hosting.
     */
    std::shared_ptr<Win32Composition> composition_;

    /**
     * @brief Browser viewport visual positioned in the host client.
     */
    ComPtr<IDCompositionVisual> visual_;

    /**
     * @brief Composition visual clipping the embedded browser bounds.
     */
    ComPtr<IDCompositionVisual> viewport_visual_;

    /**
     * @brief UI foreground visual positioned above the WebView2 surface.
     */
    ComPtr<IDCompositionVisual> overlay_;

    /**
     * @brief Client-space origin of the composited UI overlay.
     */
    SkPoint overlay_origin_{};

    /**
     * @brief Ratio between overlay pixels and browser coordinates.
     */
    SkSize overlay_ratio_{};

    /**
     * @brief Client device scale used for browser coordinates.
     */
    float host_scale_ = 0;

    /**
     * @brief Rasterization scale for the foreground overlay.
     */
    float overlay_scale_ = 0;

    /**
     * @brief Alpha effect applied to the complete browser visual.
     */
    ComPtr<IDCompositionEffectGroup> opacity_effect_;

    /**
     * @brief WebView2 visual controller used for composition and pointer forwarding.
     */
    ComPtr<ICoreWebView2CompositionController> composition_controller_;

    /**
     * @brief Registration for page-specific native cursor updates.
     */
    std::optional<EventRegistrationToken> cursor_token_;

    /**
     * @brief Unclipped visual rectangle in physical host coordinates.
     */
    RECT position_{};

    /**
     * @brief Last effective alpha committed to the browser visual.
     */
    float opacity_ = 1;

    /**
     * @brief Whether scene input is enabled for the browser.
     */
    bool enabled_ = true;

    /**
     * @brief Whether WebView2 received the active primary press.
     */
    bool pressed_ = false;

    /**
     * @brief Whether browser cursor updates should affect the desktop pointer.
     */
    bool hovering_ = false;

    /**
     * @brief Completion for the owning element's current registration.
     */
    ReadyCallback ready_;

    /**
     * @brief WebView2 controller owning native child presentation and input.
     */
    ComPtr<ICoreWebView2Controller> controller_;

    /**
     * @brief Active browser used to navigate documents.
     */
    ComPtr<ICoreWebView2> web_;

    /**
     * @brief Optional WebView2 interface used to configure the browser identity.
     */
    ComPtr<ICoreWebView2Settings2> settings_with_ua_;

    /**
     * @brief Original native UA string saved before applying an override.
     */
    std::wstring original_user_agent_;

    /**
     * @brief Most recently accepted application UA override.
     */
    std::u16string user_agent_;

    /**
     * @brief Permission callback for top-level URLs.
     */
    NavigationPolicy policy_;

    /**
     * @brief Application receiver for top-level lifecycle milestones.
     */
    NavigationObserver observer_;

    /**
     * @brief Subscription for requests and redirects.
     */
    std::optional<EventRegistrationToken> start_token_;

    /**
     * @brief Subscription for completion or failure.
     */
    std::optional<EventRegistrationToken> finish_token_;

    /**
     * @brief Identity of the newest pending navigation, ignoring obsolete completions.
     */
    std::optional<UINT64> loading_id_;

    /**
     * @brief Most recent destination of the pending navigation, including redirects.
     */
    std::string loading_url_;

    /**
     * @brief Latest page request, held until native initialization completes.
     */
    std::u16string content_;

    /**
     * @brief Source requested before asynchronous WebView2 startup completed.
     */
    bool document_pending_ = false;

    /**
     * @brief True when the requested document is literal HTML.
     */
    bool html_ = false;

    /**
     * @brief Whether the browser is visible inside the clipped viewport.
     */
    bool visible_ = false;

    /**
     * @brief Native state can lag layout during startup or a transient COM failure.
     */
    RECT controller_bounds_{};

    /**
     * @brief Visibility last submitted to the WebView2 controller.
     */
    std::optional<bool> controller_visible_;

    /**
     * @brief Last clip rectangle in physical coordinates of the owning window.
     */
    RECT outer_{};

    /**
     * @brief Last full browser viewport relative to the clip window.
     */
    RECT viewport_{};

    /**
     * @brief Last reported screen position of the browser's parent HWND.
     */
    std::optional<POINT> screen_;
};

}
#endif

/**
 * @brief Create WebView2 for a native child or the layered window visual tree.
 * @param ready Callback reporting asynchronous initialization.
 * @return Native browser or null if the SDK, runtime loader or compatible parent is unavailable.
 */
std::shared_ptr<NativeWebView> Win32Window::CreateNativeWebView(
    NativeWebView::ReadyCallback ready) {
#if defined(NXR_UI_WEBVIEW2)
    if (handle_ && !IsClosed()) {
        if (layered_ && !composition_) {
            auto composition = std::make_shared<Win32Composition>();
            if (!composition->Start(handle_)) {
                return {};
            }
            composition_ = std::move(composition);
        }
        auto browser = std::make_shared<Win32WebView>(handle_, composition_, std::move(ready));
        if (browser->Start()) {
            return browser;
        }
    }
#else
    static_cast<void>(ready);
#endif
    return {};
}

}
