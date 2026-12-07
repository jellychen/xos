/**
 * @file win32-web-view.cc
 * @brief Hosts WebView2 in the Win32 client area with independent native input and clipping.
 */

#include "win32-window.h"

#if defined(NXR_UI_WEBVIEW2)
#include "webview2-callback.h"
#include "../../unicode.h"

#include <WebView2.h>
#include <wrl/client.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <filesystem>
#endif

namespace XOS::UI::Detail {

#if defined(NXR_UI_WEBVIEW2)
namespace {

using Microsoft::WRL::ComPtr;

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
 * @brief Owns a clipped WebView2 HWND and rejects callbacks after detachment.
 */
class Win32WebView final : public NativeWebView, public std::enable_shared_from_this<Win32WebView> {
public:

    /**
     * @brief Create a hidden child that clips the complete page viewport.
     * @param parent Win32 window hosting Skia and the browser.
     * @param ready Notification when the runtime initializes or fails.
     */
    Win32WebView(HWND parent, ReadyCallback ready) : ready_(std::move(ready)) {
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
        // The loader must remain alive while any asynchronous browser callbacks are outstanding.
        static const auto module = LoadLibraryExW(
            L"WebView2Loader.dll",
            nullptr,
            LOAD_LIBRARY_SEARCH_APPLICATION_DIR | LOAD_LIBRARY_SEARCH_SYSTEM32);
        static const auto create = module ? reinterpret_cast<CreateEnvironment>(GetProcAddress(
                                                module, "CreateCoreWebView2EnvironmentWithOptions"))
                                          : nullptr;
        if (!clip_ || !create || FAILED(apartment.status_)) {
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
        callback.Attach(new WebView2Callback<Handler, ICoreWebView2Environment, decltype(complete)>(
            IID_ICoreWebView2CreateCoreWebView2EnvironmentCompletedHandler, std::move(complete)));
        return SUCCEEDED(create(nullptr, profile.c_str(), nullptr, callback.Get()));
    }

    /**
     * @brief Size the browser in physical pixels and clip it without shrinking the document.
     * @param bounds Complete document viewport in logical pixels.
     * @param clip Visible part of that viewport in logical pixels.
     * @param scale Current window pixel scale.
     */
    void Place(const SkRect& bounds, const SkRect& clip, float scale) override {
        auto       outer   = ToPixels(clip, scale);
        const bool visible = !IsRectEmpty(&outer);
        if (!visible) {
            if (visible_) {
                ShowWindow(clip_, SW_HIDE);
                if (controller_) {
                    controller_->put_IsVisible(FALSE);
                }
                visible_ = false;
            }
            return;
        }

        auto viewport = ToPixels(bounds, scale);
        OffsetRect(&viewport, -outer.left, -outer.top);
        if (!EqualRect(&outer, &outer_)) {
            SetWindowPos(
                clip_,
                nullptr,
                outer.left,
                outer.top,
                outer.right - outer.left,
                outer.bottom - outer.top,
                SWP_NOACTIVATE | SWP_NOZORDER);
            outer_ = outer;
        }
        if (!EqualRect(&viewport, &viewport_)) {
            if (controller_) {
                controller_->put_Bounds(viewport);
            }
            viewport_ = viewport;
        }
        if (!visible_) {
            ShowWindow(clip_, SW_SHOWNA);
            if (controller_) {
                controller_->put_IsVisible(TRUE);
            }
            visible_ = true;
        }
        // Native popup and accessibility coordinates can change even with unchanged layout.
        POINT screen{};
        if (controller_ && ClientToScreen(clip_, &screen) &&
            (!screen_ || screen.x != screen_->x || screen.y != screen_->y)) {
            controller_->NotifyParentWindowPositionChanged();
            screen_ = screen;
        }
    }

    /**
     * @brief Load or queue the latest URL or HTML until the controller is ready.
     * @param content UTF-8 URL or literal HTML.
     * @param html True for a literal document.
     */
    void Navigate(std::string_view content, bool html) override {
        content_ = ToUtf16(content);
        html_    = html;
        LoadDocument();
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
            return false;
        }
        BOOL enabled = FALSE;
        switch (command) {
        case Command::RELOAD: return SUCCEEDED(web_->Reload());
        case Command::STOP:   return SUCCEEDED(web_->Stop());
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
                IID_ICoreWebView2_21, reinterpret_cast<void**>(extended.GetAddressOf())))) {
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
                    IID_ICoreWebView2ExecuteScriptWithResultCompletedHandler, std::move(complete)));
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
            IID_ICoreWebView2ExecuteScriptCompletedHandler, std::move(complete)));
        return SUCCEEDED(web_->ExecuteScript(source.c_str(), nativeCallback.Get()));
    }

    /**
     * @brief Enter native WebView2 keyboard handling.
     */
    void Focus() override {
        if (controller_ && visible_ && IsWindowEnabled(clip_)) {
            controller_->MoveFocus(COREWEBVIEW2_MOVE_FOCUS_REASON_PROGRAMMATIC);
        }
    }

    /**
     * @brief Retain the browser document while enabling or disabling native input.
     * @param enabled True when the browser may receive user input.
     */
    void SetInputEnabled(bool enabled) override {
        if (clip_ && (IsWindowEnabled(clip_) != FALSE) != enabled) {
            EnableWindow(clip_, enabled ? TRUE : FALSE);
        }
    }

private:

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
            IID_ICoreWebView2CreateCoreWebView2ControllerCompletedHandler, std::move(complete)));
        if (FAILED(environment->CreateCoreWebView2Controller(clip_, callback.Get()))) {
            Report(false);
        }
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
        controller_->put_Bounds(viewport_);
        controller_->put_IsVisible(visible_);
        ComPtr<ICoreWebView2Settings> settings;
        if (SUCCEEDED(web_->get_Settings(settings.GetAddressOf()))) {
            settings->put_IsWebMessageEnabled(FALSE);
            settings->put_AreHostObjectsAllowed(FALSE);
            settings->QueryInterface(
                IID_ICoreWebView2Settings2,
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
        LoadDocument();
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
            IID_ICoreWebView2NavigationStartingEventHandler, std::move(start)));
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
            IID_ICoreWebView2NavigationCompletedEventHandler, std::move(finish)));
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
        if (observer_) {
            BOOL success = FALSE;
            args.get_IsSuccess(&success);
            COREWEBVIEW2_WEB_ERROR_STATUS error{};
            if (!success) {
                args.get_WebErrorStatus(&error);
            }
            observer_(
                success ? WebNavigationPhase::FINISHED : WebNavigationPhase::FAILED,
                GetSource(),
                success ? std::string{} : "WebView2 error " + std::to_string(error));
        }
    }

    /**
     * @brief Navigate the ready browser using its current UTF-16 document.
     */
    void LoadDocument() {
        if (!web_) {
            return;
        }
        const std::wstring document(content_.begin(), content_.end());
        if (html_) {
            web_->NavigateToString(document.c_str());
        } else {
            web_->Navigate(document.c_str());
        }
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
     * @brief Latest page request, held until native initialization completes.
     */
    std::u16string content_ = u"about:blank";

    /**
     * @brief True when the requested document is literal HTML.
     */
    bool html_ = false;

    /**
     * @brief Whether the browser is visible inside the clipped viewport.
     */
    bool visible_ = false;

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
 * @brief Create WebView2 for a Win32 window using ordinary client composition.
 * @param ready Callback reporting asynchronous initialization.
 * @return Native browser or null if the SDK, runtime loader or compatible parent is unavailable.
 */
std::shared_ptr<NativeWebView> Win32Window::CreateNativeWebView(
    NativeWebView::ReadyCallback ready) {
#if defined(NXR_UI_WEBVIEW2)
    if (handle_ && !IsClosed() && !layered_) {
        auto browser = std::make_shared<Win32WebView>(handle_, std::move(ready));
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
