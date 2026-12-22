/**
 * @file native-web-view.cc
 * @brief Exercises the installed UI against a native browser using offline HTML.
 */

#include "ui/builder/layout-builder.h"
#include "ui/backend/application.h"
#include "ui/backend/window-options.h"
#include "ui/view/base/element-host.h"
#include "ui/view/base/element-group.h"
#include "ui/view/controller/basic/button.h"
#include "ui/view/controller/ext/web.h"

#include <cmath>
#include <functional>
#include <iostream>
#include <optional>

#if defined(_WIN32)
#include <windows.h>
#endif

namespace XOS::UI {

#if defined(__linux__)
/**
 * @brief Type a keystroke through the X11 test server.
 * @param title Title of the target window.
 * @return True when the press and release were submitted.
 */
bool TypeX11WebViewKey(std::string_view title);
#endif

namespace {

using namespace std::chrono_literals;

/**
 * @brief Captures policy decisions from the native browser's main frame.
 */
class NavigationProbe final : public WebNavigationDelegate {
public:

    /**
     * @brief Prevent the fixture from loading its blocked URL.
     * @param view Browser initiating the navigation.
     * @param url Requested address.
     * @return False for the fixture's reserved test address.
     */
    bool ShouldNavigate(WebView& view, std::string_view url) override {
        static_cast<void>(view);
        if (url != "https://blocked.invalid/ui-fixture") {
            return true;
        }
        blocked_ = true;
        return false;
    }

    /**
     * @brief Count native completions so reload cannot inspect the previous document.
     * @param view Browser reporting navigation progress.
     * @param phase Current navigation phase.
     * @param url Current document address.
     * @param error Native error text when navigation failed.
     */
    void OnNavigation(
        WebView&           view,
        WebNavigationPhase phase,
        std::string_view   url,
        std::string_view   error) override {
        static_cast<void>(view);
        static_cast<void>(url);
        static_cast<void>(error);
        if (phase == WebNavigationPhase::FINISHED) {
            ++finished_;
        }
    }

    /**
     * @brief Whether the native browser consulted the delegate for the blocked address.
     */
    bool blocked_ = false;

    /**
     * @brief Number of successful top-level loads observed in this window.
     */
    unsigned finished_ = 0;
};

/**
 * @brief Pump the application's native events until a test condition succeeds or times out.
 * @param app Application owning the WebView and Skia window.
 * @param condition Current test condition, evaluated on the UI thread.
 * @return True when the condition succeeds within the time budget.
 */
bool PumpUntil(Application& app, const std::function<bool()>& condition) {
    const auto deadline = Window::Clock::now() + 15s;
    while (Window::Clock::now() < deadline && app.Pump(20ms)) {
        if (condition()) {
            return true;
        }
    }
    return false;
}

/**
 * @brief Evaluate a boolean assertion against the loaded document.
 * @param app Application that dispatches the asynchronous result.
 * @param browser Browser holding the current document.
 * @param script JavaScript expression expected to return true.
 * @return True when the browser returns a successful JSON true result.
 */
bool CheckScript(Application& app, WebView& browser, std::string_view script) {
    const auto result = std::make_shared<std::optional<bool>>();
    return browser.EvaluateJavaScript(
               script,
               [result](auto json, auto error) { *result = json == "true" && error.empty(); }) &&
           PumpUntil(app, [&] { return result->has_value(); }) && result->value();
}

#if defined(_WIN32)
/**
 * @brief Confirm that WebView2 pixels are blended with the layered window and receive input.
 * @param app Native event loop owning the fixture.
 * @param window Layered window presenting the Skia background.
 * @param browser Attached visual browser displaying the offline fixture.
 * @param submitted Latest geometry submitted in the requested Skia mode.
 * @return True when the resized window presents composited pixels and delivers the DOM click.
 */
bool CheckLayeredBrowser(
    Application&         app,
    Window&              window,
    ElementGroup&        root,
    WebView&             browser,
    const WindowMetrics& submitted) {
    const auto native = FindWindowW(nullptr, L"UI WebView release check");
    if (!native || GetWindowThreadProcessId(native, nullptr) != GetCurrentThreadId()) {
        return false;
    }
    if (!CheckScript(
            app,
            browser,
            "const patch = document.createElement('button'); "
            "patch.style = 'position:absolute;left:8px;top:8px;width:48px;height:48px;"
            "background:#e03020;border:0;padding:0'; "
            "patch.onclick = () => document.title = 'layered click'; "
            "patch.oncontextmenu = event => { event.preventDefault(); "
            "if (event.button === 2) document.title = 'layered context'; }; "
            "document.body.append(patch); "
            "document.querySelector('input').style.display = 'none'; true")) {
        return false;
    }

    const auto& bounds = browser.GetBounds();
    const auto  scale  = window.GetMetrics().scale_;
    const auto  pixel  = [&](float x, float y) {
        return POINT{
            std::lround((bounds.left() + x) * scale), std::lround((bounds.top() + y) * scale)};
    };
    const auto click = pixel(22, 22);
    const auto clear = pixel(160, 90);
    const auto match = [&](POINT point, COLORREF expected) {
        if (!ClientToScreen(native, &point)) {
            return false;
        }
        const auto screen = GetDC(nullptr);
        if (!screen) {
            return false;
        }
        const auto actual = GetPixel(screen, point.x, point.y);
        ReleaseDC(nullptr, screen);
        const auto close = [](int left, int right) { return std::abs(left - right) <= 8; };
        return actual != CLR_INVALID && close(GetRValue(actual), GetRValue(expected)) &&
               close(GetGValue(actual), GetGValue(expected)) &&
               close(GetBValue(actual), GetBValue(expected));
    };
    const auto paintsExpectedPixels = [&] {
        return match(click, RGB(224, 48, 32)) && match(clear, RGB(32, 64, 96));
    };
    if (!PumpUntil(app, paintsExpectedPixels)) {
        return false;
    }
    const auto width  = window.GetMetrics().pixel_width_ + 36;
    const auto height = window.GetMetrics().pixel_height_ + 20;
    if (!SetWindowPos(
            native, nullptr, 0, 0, width, height, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE) ||
        !PumpUntil(app, [&] {
            return submitted.pixel_width_ == width && submitted.pixel_height_ == height &&
                   paintsExpectedPixels();
        })) {
        return false;
    }
    const auto location = MAKELPARAM(click.x, click.y);
    // Put a live Skia control over the DOM button. Both paint and input must
    // switch layers together, including capture, keyboard activation and removal.
    auto overlay = std::make_shared<Button>();
    auto clicks = std::make_shared<int>(0);
    overlay->SetOnClick([clicks] { ++*clicks; });
    if (!overlay->SetAttribute("position", "absolute") ||
        !overlay->SetAttribute("left", std::to_string(bounds.left() + 8)) ||
        !overlay->SetAttribute("top", std::to_string(bounds.top() + 8)) ||
        !overlay->SetAttribute("button-color", "#1070D0") ||
        !overlay->SetSize({48, 48}) || !root.AddChild(overlay)) return false;
    browser.SetForegroundElement(overlay);
    if (!PumpUntil(app, [&] { return match(click, RGB(16, 112, 208)); })) return false;
    const auto outside = MAKELPARAM(clear.x, clear.y);
    SendMessageW(native, WM_LBUTTONDOWN, MK_LBUTTON, location);
    SendMessageW(native, WM_MOUSEMOVE, MK_LBUTTON, outside);
    SendMessageW(native, WM_LBUTTONUP, 0, outside);
    if (*clicks != 0 || GetCapture() == native) return false;
    SendMessageW(native, WM_LBUTTONDOWN, MK_LBUTTON, location);
    SendMessageW(native, WM_LBUTTONUP, 0, location);
    if (*clicks != 1) return false;
    SendMessageW(native, WM_KEYDOWN, VK_RETURN, 1);
    if (*clicks != 2 || !CheckScript(app, browser, "document.title !== 'layered click'")) {
        return false;
    }
    if (!root.RemoveChild(*overlay) || !PumpUntil(app, paintsExpectedPixels)) return false;
    SendMessageW(native, WM_LBUTTONDOWN, MK_LBUTTON, location);
    SendMessageW(native, WM_LBUTTONUP, 0, location);
    if (!PumpUntil(app, [&] { return browser.GetNavigationState().title_ == "layered click"; })) {
        return false;
    }
    auto screen = click;
    if (!ClientToScreen(native, &screen)) {
        return false;
    }
    SendMessageW(native, WM_CONTEXTMENU, reinterpret_cast<WPARAM>(native),
                 MAKELPARAM(screen.x, screen.y));
    return PumpUntil(app, [&] { return browser.GetNavigationState().title_ == "layered context"; });
}
#endif

}

/**
 * @brief Check XML attachment, GPU composition, browser APIs and native teardown.
 * @param kind Selected native backend, or automatic desktop selection.
 * @param layered True for the Win32 per-pixel-alpha window and its visual browser.
 * @param mode Expected Skia submission mode.
 * @return True when the offline release fixture passes on the chosen backend.
 */
bool CheckNativeWebView(BackendKind kind, bool layered, RenderMode mode) {
    const auto app = Application::Create(kind);
    if (!app) {
        std::cerr << "Could not open the requested desktop backend.\n";
        return false;
    }
    constexpr char kWindowTitle[] = "UI WebView release check";
    WindowOptions  options;
    options.title_         = kWindowTitle;
    options.width_         = 360;
    options.height_        = 260;
    options.layered_       = layered;
    options.always_on_top_ = layered;
    options.render_mode_   = mode;
    const auto  window     = app->OpenWindow(options);
    std::string error;
    bool xmlBlocked = false;
    bool xmlFinished = false;
    LayoutOptions layout;
    layout.on_event_ = [&](std::string_view action, ViewEvent& event) {
        const auto* detail = std::get_if<WebNavigationEvent>(&event.GetValue());
        if (!detail) {
            return;
        }
        if (action == "check-url" && detail->url_ == "https://blocked.invalid/xml-fixture") {
            xmlBlocked = true;
            event.PreventDefault();
        } else if (action == "loaded" && event.GetPhase() == EventPhase::BUBBLE) {
            xmlFinished = true;
        }
    };
    const auto  root = std::dynamic_pointer_cast<ElementGroup>(BuildLayoutXml(
        R"(<Flex width="100%" height="100%" padding="12" gap="8" background="#204060"
                 on-bubble-navigation-finished="loaded">
             <Button id="button" width="180" height="32" text="Skia button" />
             <WebView id="browser" width="200" height="120" user-agent="UI-Release/1.0"
                      on-navigation-request="check-url"
                      html="&lt;title&gt;UI release fixture&lt;/title&gt;&lt;input value='offline'&gt;" />
           </Flex>)",
        layout,
        error));
    const auto  browser =
        root ? std::dynamic_pointer_cast<WebView>(root->FindViewById("browser")) : nullptr;
    const auto button = root ? root->FindViewById("button") : nullptr;
    if (!window || !browser || !button) {
        std::cerr << "Could not build the release fixture " << error << '\n';
        return false;
    }

    const auto delegate = std::make_shared<NavigationProbe>();
    browser->SetNavigationDelegate(delegate);
    WindowMetrics submitted;
    bool          painted = false;
    window->SetFrameSubmissionCallback([&](const FrameSubmission& frame) {
        painted = frame.render_mode_ == mode &&
                  frame.gpu_readback_ == Window::Clock::duration::zero() &&
                  !button->GetBounds().isEmpty();
        if (painted) {
            submitted = frame.metrics_;
        }
    });
    const auto host   = ElementHost::Attach(window, root);
    const auto loaded = [&] {
        const auto state = browser->GetNavigationState();
        return browser->GetStatus() == WebView::Status::READY && !state.loading_ &&
               state.title_ == "UI release fixture";
    };
    std::string_view phase  = "load local HTML and submit the requested Skia frame";
    const bool       passed = [&] {
        if (!host ||
            !PumpUntil(
                *app,
                [&] {
                    return (painted && loaded()) ||
                           browser->GetStatus() == WebView::Status::UNAVAILABLE;
                }) ||
            !painted || !loaded()) {
            return false;
        }
        phase = "evaluate JavaScript and check the initial user agent and viewport";
        if (!CheckScript(
                *app,
                *browser,
                "navigator.userAgent === 'UI-Release/1.0' && "
#if defined(_WIN32)
                      // WebView2 rounds through device pixels at fractional DPI (350 px
                      // at 175% can be reported as 201 CSS px). Keep integral scales exact.
                      "Math.abs(window.innerWidth - 200) <= (Number.isInteger(devicePixelRatio) ? 0 : 1) && "
#else
                      "window.innerWidth === 200 && "
#endif
                      "document.querySelector('input').value === 'offline'")) {
            return false;
        }
        phase = "cancel an enqueued source before it can replace the current page";
        browser->SetHtml("<title>Unexpected navigation</title>");
        if (browser->SetUrl("https:///missing-host") || !browser->StopLoading() ||
            !CheckScript(*app, *browser, "document.title === 'UI release fixture'") ||
            !loaded()) {
            return false;
        }
        // Restore the configured source for the later attachment and reload assertions.
        browser->SetHtml("<title>UI release fixture</title><input value='offline'>");
        const auto replay = delegate->finished_;
        if (!PumpUntil(*app, [&] { return loaded() && delegate->finished_ > replay; })) {
            return false;
        }
        phase = "observe native completion and block a navigation through XML";
        if (!xmlFinished || !browser->EvaluateJavaScript(
                "location.href = 'https://blocked.invalid/xml-fixture'", [](auto, auto) {}) ||
            !PumpUntil(*app, [&] { return xmlBlocked; }) ||
            !CheckScript(*app, *browser, "document.title === 'UI release fixture'")) {
            return false;
        }
        phase = "block top-level navigation through the delegate";
        if (!browser->EvaluateJavaScript(
                "location.href = 'https://blocked.invalid/ui-fixture'", [](auto, auto) {}) ||
            !PumpUntil(*app, [&] { return delegate->blocked_; })) {
            return false;
        }
        phase               = "reload with the restored user agent";
        const auto finished = delegate->finished_;
        if (!browser->SetCustomUserAgent({}) || !browser->Reload() ||
            !PumpUntil(*app, [&] { return loaded() && delegate->finished_ > finished; }) ||
            !CheckScript(
                *app,
                *browser,
                "navigator.userAgent !== 'UI-Release/1.0' && "
                      "document.querySelector('input').value === 'offline'")) {
            return false;
        }
#if defined(__linux__)
        if (kind == BackendKind::X11) {
            phase = "type through the X11 window into the focused HTML input";
            if (!browser->RequestFocus() ||
                !CheckScript(
                    *app,
                    *browser,
                    "const editor = document.querySelector('input'); editor.focus(); "
                    "editor.setSelectionRange(7, 7); "
                    "editor.addEventListener('keyup', () => document.title = 'key released'); "
                    "document.activeElement === editor") ||
                !TypeX11WebViewKey(kWindowTitle) ||
                !PumpUntil(
                    *app, [&] { return browser->GetNavigationState().title_ == "key released"; }) ||
                !CheckScript(
                    *app, *browser, "document.querySelector('input').value === 'offlinea'")) {
                return false;
            }
        }
        phase = "forward the scene context gesture to the WPE page";
        if (!CheckScript(
                *app,
                *browser,
                "document.oncontextmenu = event => { event.preventDefault(); "
                "if (event.button === 2) document.title = 'context delivered'; }; true")) {
            return false;
        }
        const auto& bounds = browser->GetBounds();
        host->OnPointer({PointerEvent::Type::CONTEXT_MENU, bounds.centerX(), bounds.centerY()});
        if (!PumpUntil(*app, [&] { return browser->GetNavigationState().title_ == "context delivered"; })) {
            return false;
        }
#endif
#if defined(_WIN32)
        if (layered) {
            phase = "blend the webpage over Skia and deliver an HWND mouse click";
            if (!CheckLayeredBrowser(*app, *window, *root, *browser, submitted)) {
                return false;
            }
        }
#endif
        phase = "detach and reattach the native browser";
        if (!root->RemoveChild(*browser) ||
            !PumpUntil(*app, [&] { return browser->GetStatus() == WebView::Status::DETACHED; }) ||
            !root->AddChild(browser) || !PumpUntil(*app, loaded)) {
            return false;
        }
        phase = "synchronize the browser viewport after consecutive resizes";
        if (!CheckScript(*app, *browser,
                         "window.onresize = () => document.title = innerWidth + 'x' + innerHeight;"
                         "true")) {
            return false;
        }
        for (const auto width : {"280", "160", "254", "186"}) {
            painted = false;
            if (!browser->SetAttribute("width", width) || !PumpUntil(*app, [&] { return painted; })) {
                return false;
            }
        }
        return PumpUntil(*app, [&] {
            const auto title = browser->GetNavigationState().title_;
#if defined(_WIN32)
            if (submitted.scale_ != std::floor(submitted.scale_)) {
                return title == "186x120" || title == "187x120" ||
                       title == "186x121" || title == "187x121";
            }
#endif
            return title == "186x120";
        });
    }();
    if (!passed) {
        std::cerr << "WebView release check failed while trying to " << phase << " (status "
                  << static_cast<int>(browser->GetStatus()) << ", Skia frame " << painted << ").\n";
    }
    window->SetFrameSubmissionCallback({});
    window->Close();
    // Closing is deferred until native dispatch releases the window client.
    app->Pump(0ms);
    if (passed && browser->GetStatus() != WebView::Status::DETACHED) {
        std::cerr << "Window closure did not retire the attached browser.\n";
        return false;
    }
    return passed;
}

int RunNativeWebViewChecks(int argc, char** argv) {
    auto kind = BackendKind::AUTOMATIC;
    auto mode = RenderMode::GPU;
    bool layered = false;
    const auto usage = [] {
        std::cerr << "WebView arguments: "
                     "[x11|wayland] [--cpu] or [layered|layered-gpu]\n";
        return 1;
    };
    for (int index = 1; index < argc; ++index) {
        const std::string_view argument(argv[index]);
        if (argument == "--cpu" && !layered && mode == RenderMode::GPU) {
            mode = RenderMode::CPU;
        } else if ((argument == "x11" || argument == "wayland") && !layered &&
                   kind == BackendKind::AUTOMATIC) {
            kind = argument == "x11" ? BackendKind::X11 : BackendKind::WAYLAND;
#if defined(_WIN32)
        } else if ((argument == "layered" || argument == "layered-gpu") && argc == 2) {
            layered = true;
            mode = argument == "layered" ? RenderMode::CPU : RenderMode::GPU;
#endif
        } else {
            return usage();
        }
    }
    if (!CheckNativeWebView(kind, layered, mode)) return 1;
    std::cout << "Native WebView release check passed\n";
    return 0;
}

}

#if defined(XOS_UI_STANDALONE_WEBVIEW_TEST)
int main(int argc, char** argv) {
    return XOS::UI::RunNativeWebViewChecks(argc, argv);
}
#endif
