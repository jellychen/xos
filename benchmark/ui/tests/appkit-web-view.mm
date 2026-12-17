/**
 * @file appkit-web-view.mm
 * @brief Verifies WebKit and Skia share a live AppKit window.
 */

#include "ui/builder/layout-builder.h"
#include "ui/platform/application.h"
#include "ui/view/views.h"

#include <iostream>

#import <AppKit/AppKit.h>
#import <WebKit/WebKit.h>

namespace XOS::UI {
namespace {

/**
 * @brief Records navigation completion and rejects the fixture's blocked address.
 */
class NavigationProbe final : public WebNavigationDelegate {
public:

    /**
     * @brief Decide whether the fixture's native request can proceed.
     * @param view Browser asking for permission.
     * @param url Requested top-level destination.
     * @return False only for the blocked test destination.
     */
    bool ShouldNavigate(WebView& view, std::string_view url) override {
        static_cast<void>(view);
        if (url.starts_with("https://blocked.invalid/")) {
            blocked_ = true;
            return false;
        }
        return true;
    }

    /**
     * @brief Note the completion reported for the offline fixture page.
     * @param view Browser delivering the event.
     * @param phase Native navigation phase.
     * @param url Current document URL.
     * @param error Native error text on failure.
     */
    void OnNavigation(
        WebView&           view,
        WebNavigationPhase phase,
        std::string_view   url,
        std::string_view   error) override {
        static_cast<void>(view);
        static_cast<void>(url);
        static_cast<void>(error);
        finished_ |= phase == WebNavigationPhase::FINISHED;
    }

    /**
     * @brief Whether native policy rejected the blocked URL.
     */
    bool blocked_ = false;

    /**
     * @brief Whether native navigation reported a successful completion.
     */
    bool finished_ = false;
};

/**
 * @brief Locate the hosted browser below the native clipping child.
 * @param client Root native content view.
 * @return Browser under test, or nil if there is no attached child.
 */
WKWebView* FindBrowser(NSView* client) {
    for (NSView* clip in client.subviews) {
        for (NSView* view in clip.subviews) {
            if ([view isKindOfClass:WKWebView.class]) {
                return static_cast<WKWebView*>(view);
            }
        }
    }
    return nil;
}

}

/**
 * @brief Exercise native browser layout, offline HTML and show/hide/removal with live Skia.
 * @param app Application owning the native run loop.
 * @return True once both rendering paths and browser lifecycle complete.
 */
bool CheckAppKitWebView(Application& app) {
    using namespace std::chrono_literals;
    auto window = app.OpenWindow(
        {.title_       = "NXR WebView check",
         .width_       = 340,
         .height_      = 260,
         .render_mode_ = RenderMode::GPU});
    if (!window) {
        return false;
    }
    NSWindow* frame = nil;
    for (NSWindow* candidate in NSApp.windows) {
        if ([candidate.title isEqualToString:@"NXR WebView check"]) {
            frame = candidate;
            break;
        }
    }
    std::string error;
    auto        root = std::dynamic_pointer_cast<ElementGroup>(BuildLayoutXml(
        R"(<Flex width="100%" height="100%" padding="12" gap="8">
             <Button id="action" width="180" height="30" text="Skia button" />
             <WebView id="browser" width="200" height="120"
                      html="&lt;title&gt;NXR composition&lt;/title&gt;&lt;input autofocus&gt;" />
           </Flex>)",
        {},
        error));
    auto        browser =
        root ? std::dynamic_pointer_cast<WebView>(root->FindViewById("browser")) : nullptr;
    auto host = browser ? ElementHost::Attach(window, root) : nullptr;
    if (!frame || !host || !browser->SetCustomUserAgent("NXR-WebView-Test/1.0") ||
        browser->SetCustomUserAgent("Invalid\r\nHeader: true")) {
        window->Close();
        return false;
    }
    auto delegate = std::make_shared<NavigationProbe>();
    browser->SetNavigationDelegate(delegate);
    auto action            = root->FindViewById("action");
    bool clicked           = false;
    bool userAgentVerified = false;
    action->AddEventListener("click", EventPhase::TARGET, [&](ViewEvent&) { clicked = true; });
    bool skiaPainted = false;
    window->SetFrameSubmissionCallback([&](const FrameSubmission& submit) {
        skiaPainted |= submit.metrics_.pixel_width_ > 0 && !action->GetBounds().isEmpty();
    });

    enum class Phase {
        LOAD,
        SCRIPT,
        RESTORE,
        POLICY,
        RESIZE,
        MODAL,
        UNBLOCK,
        HIDE,
        SHOW,
        DETACH,
        REATTACH,
        DONE
    };
    std::shared_ptr<Window> dialog;
    auto       phase    = Phase::LOAD;
    WKWebView* native   = nil;
    const auto deadline = Window::Clock::now() + 8s;
    const auto timer    = app.StartTimer(25ms, true, [&] {
        if (window->IsClosed()) {
            return;
        }
        if (Window::Clock::now() >= deadline) {
            auto* child = FindBrowser(frame.contentView);
            std::cerr << "WebView fixture stopped at phase " << static_cast<int>(phase)
                      << ", Skia=" << skiaPainted
                      << ", browser=" << static_cast<int>(browser->GetStatus())
                      << ", title=" << (child.title.UTF8String ?: "") << '\n';
            window->Close();
            return;
        }
        switch (phase) {
        case Phase::LOAD: {
            auto*      child  = FindBrowser(frame.contentView);
            const auto bounds = browser->GetBounds();
            if (skiaPainted && delegate->finished_ &&
                [child.title isEqualToString:@"NXR composition"] &&
                NSEqualRects(
                    child.superview.frame,
                    NSMakeRect(bounds.x(), bounds.y(), bounds.width(), bounds.height()))) {
                native = child;
                if (browser->EvaluateJavaScript(
                        "navigator.userAgent === 'NXR-WebView-Test/1.0'",
                        [&](auto json, auto error) {
                            userAgentVerified = json == "true" && error.empty();
                        })) {
                    phase = Phase::SCRIPT;
                }
            }
            break;
        }
        case Phase::SCRIPT:
            if (userAgentVerified && browser->GetNavigationState().title_ == "NXR composition") {
                userAgentVerified = false;
                if (browser->SetCustomUserAgent({}) && browser->EvaluateJavaScript(
                        "navigator.userAgent.includes('AppleWebKit/') && "
                        "navigator.userAgent.includes(' Version/') && "
                        "navigator.userAgent.includes(' Safari/') && "
                        "window.innerWidth === 200",
                        [&](auto json, auto error) {
                            userAgentVerified = json == "true" && error.empty();
                        })) {
                    phase = Phase::RESTORE;
                }
            }
            break;
        case Phase::RESTORE:
            if (userAgentVerified &&
                browser->EvaluateJavaScript(
                    "window.location.href = 'https://blocked.invalid/'", [](auto, auto) {})) {
                phase = Phase::POLICY;
            }
            break;
        case Phase::POLICY:
            if (delegate->blocked_) {
                const auto point =
                    SkPoint::Make(action->GetBounds().centerX(), action->GetBounds().centerY());
                host->OnPointer({PointerEvent::Type::DOWN, point.x(), point.y()});
                host->OnPointer({PointerEvent::Type::UP, point.x(), point.y()});
                if (browser->SetAttribute("width", "174")) {
                    phase = Phase::RESIZE;
                }
            }
            break;
        case Phase::RESIZE:
            if (FindBrowser(frame.contentView) == native && native.frame.size.width == 174) {
                dialog = app.OpenWindow({.title_ = "WebView modal", .width_ = 180, .height_ = 100,
                                         .modal_ = true, .owner_ = window});
                if (!dialog) {
                    window->Close();
                    return;
                }
                skiaPainted = false;
                window->RequestFrame();
                phase = Phase::MODAL;
            }
            break;
        case Phase::MODAL: {
            NSView* clip = native.superview;
            const auto center = NSMakePoint(NSMidX(clip.frame), NSMidY(clip.frame));
            if (skiaPainted && window->IsInputBlocked() && clip && !clip.hidden &&
                ![clip hitTest:center]) {
                dialog->Close();
                phase = Phase::UNBLOCK;
            }
            break;
        }
        case Phase::UNBLOCK: {
            NSView* clip = native.superview;
            const auto center = NSMakePoint(NSMidX(clip.frame), NSMidY(clip.frame));
            if (!window->IsInputBlocked() && !clip.hidden && [clip hitTest:center]) {
                browser->SetVisible(false);
                phase = Phase::HIDE;
            }
            break;
        }
        case Phase::HIDE:
            if (native.superview.hidden) {
                browser->SetVisible(true);
                phase = Phase::SHOW;
            }
            break;
        case Phase::SHOW:
            if (!native.superview.hidden && [native.title isEqualToString:@"NXR composition"] &&
                root->RemoveChild(*browser)) {
                phase = Phase::DETACH;
            }
            break;
        case Phase::DETACH:
            if (browser->GetStatus() == WebView::Status::DETACHED &&
                !FindBrowser(frame.contentView) && root->AddChild(browser)) {
                phase = Phase::REATTACH;
            }
            break;
        case Phase::REATTACH:
            if (browser->GetStatus() == WebView::Status::READY &&
                FindBrowser(frame.contentView) != native) {
                phase = Phase::DONE;
                window->Close();
            }
            break;
        case Phase::DONE: break;
        }
    });
    if (!timer) {
        window->SetFrameSubmissionCallback({});
        window->Close();
        return false;
    }
    app.Run();
    app.CancelTimer(timer);
    window->SetFrameSubmissionCallback({});
    return clicked && phase == Phase::DONE && browser->GetStatus() == WebView::Status::DETACHED;
}

}
