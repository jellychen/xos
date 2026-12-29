/**
 * @file appkit-web-view.mm
 * @brief Embeds the platform's WebKit view in an AppKit client area.
 */

#include "appkit-window.h"

#include "appkit-raster-image.h"
#include "appkit-web-navigation.h"

#import <AppKit/AppKit.h>
#import <QuartzCore/QuartzCore.h>
#import <WebKit/WebKit.h>

/**
 * @brief Enables hit testing on the browser clip and keeps decorative overlays passive.
 */
@interface                NXRWebForegroundView : NSView
@property(nonatomic) BOOL allowsInput;
@end

@implementation NXRWebForegroundView

/**
 * @brief Exclude passive or disabled browser layers from native hit testing.
 * @param point Incoming native position.
 * @return Native hit when enabled, or nil to continue in the underlying view.
 */
- (NSView*)hitTest:(NSPoint)point {
    return self.allowsInput ? [super hitTest:point] : nil;
}

@end

namespace XOS::UI::Detail {
namespace {

/**
 * @brief Build the desktop Safari product suffix for the system WebKit user agent.
 * @return Borrowed immutable suffix, or nil if the system Safari version is unavailable.
 */
NSString* DesktopWebKitUserAgentSuffix() {
    /*
     * Cache the system version so constructing more controls does no bundle lookup.
     */
    static NSString* const suffix = []() -> NSString* {
        NSURL* bundleUrl =
            [NSWorkspace.sharedWorkspace URLForApplicationWithBundleIdentifier:@"com.apple.Safari"];
        if (!bundleUrl) {
            return nil;
        }
        id version = [[NSBundle bundleWithURL:bundleUrl]
            objectForInfoDictionaryKey:@"CFBundleShortVersionString"];
        if (![version isKindOfClass:NSString.class]) {
            return nil;
        }

        /*
         * WebKit generates the platform and engine tokens. Its Safari product build is frozen.
         */
        return [NSString stringWithFormat:@"Version/%@ Safari/605.1.15", version];
    }();
    return suffix;
}

/**
 * @brief Keeps the full browser viewport behind a rectangular AppKit clipping view.
 */
class AppKitWebView final : public NativeWebView,
                            public std::enable_shared_from_this<AppKitWebView> {
public:

    /**
     * @brief Embed a hidden browser until its Yoga geometry becomes available.
     * @param parent Flipped AppKit client view that owns this browser's placement.
     */
    explicit AppKitWebView(NSView* parent) {
        clip_                     = [[NXRWebForegroundView alloc] initWithFrame:NSZeroRect];
        clip_.allowsInput         = YES;
        clip_.wantsLayer          = YES;
        clip_.layer.masksToBounds = YES;
        clip_.hidden              = YES;
        [parent addSubview:clip_];
    }

    /**
     * @brief Start WebKit on the main queue after the current frame can submit.
     * @param ready Initialization result, ignored after owner teardown.
     */
    void Start(ReadyCallback ready) {
        const auto weak = weak_from_this();
        dispatch_async(dispatch_get_main_queue(), ^{
          if (const auto self = weak.lock()) {
              self->CreateBrowser();
              ready(self->browser_ != nil);
          }
        });
    }

    /**
     * @brief Retire page loading and remove the native child.
     */
    ~AppKitWebView() override {
        [browser_ stopLoading];
        [clip_ removeFromSuperview];
    }

    /**
     * @brief Position in points and leave backing scale changes to AppKit.
     * @param bounds Complete page viewport in window-local points.
     * @param clip Visible portion in window-local points.
     * @param scale Device scale, applied by the native view tree.
     */
    void Place(const SkRect& bounds, const SkRect& clip, float scale) override {
        static_cast<void>(scale);
        if (clip.isEmpty()) {
            if (!clip_.hidden) {
                clip_.hidden = YES;
            }
            return;
        }
        const auto outer = NSMakeRect(clip.x(), clip.y(), clip.width(), clip.height());
        const auto inner = NSMakeRect(
            bounds.x() - clip.x(),
            clip.bottom() - bounds.bottom(),
            bounds.width(),
            bounds.height());
        if (!NSEqualRects(clip_.frame, outer)) {
            clip_.frame = outer;
        }
        if (!NSEqualRects(page_frame_, inner)) {
            page_frame_    = inner;
            browser_.frame = inner;
        }
        if (foreground_) {
            const auto overlay = NSMakeRect(
                inner.origin.x + foreground_bounds_.left(),
                NSMaxY(inner) - foreground_bounds_.bottom(),
                foreground_bounds_.width(),
                foreground_bounds_.height());
            if (!NSEqualRects(foreground_.frame, overlay)) {
                foreground_.frame = overlay;
            }
        }
        if (clip_.hidden) {
            clip_.hidden = NO;
        }
    }

    /**
     * @brief Load the new page through WebKit's independent navigation machinery.
     * @param content UTF-8 URL or literal HTML.
     * @param html True for a literal document.
     */
    void Navigate(std::string_view content, bool html) override {
        document_ = [[NSString alloc] initWithBytes:content.data()
                                             length:content.size()
                                           encoding:NSUTF8StringEncoding];
        html_     = html;
        LoadDocument();
    }

    /**
     * @brief Update the custom identity used in subsequent WebKit requests.
     * @param value UTF-8 override; empty restores WebKit's default identity.
     * @return True when the override is convertible to NSString.
     */
    bool SetUserAgent(std::string_view value) override {
        user_agent_              = value.empty() ? nil
                                                 : [[NSString alloc] initWithBytes:value.data()
                                                               length:value.size()
                                                             encoding:NSUTF8StringEncoding];
        browser_.customUserAgent = user_agent_;
        return value.empty() || user_agent_ != nil;
    }

    /**
     * @brief Run an explicit WebKit history or load operation.
     * @param command Browser operation requested by the host.
     * @return True when the operation could be sent to WebKit.
     */
    bool Perform(Command command) override {
        if (!browser_) {
            if (command == Command::STOP && document_) {
                document_ = nil;
                return true;
            }
            return false;
        }
        switch (command) {
        case Command::RELOAD:

            /*
             * Inline HTML has no network request for WebKit to replay.
             */
            if (html_ &&
                (!browser_.URL || [browser_.URL.absoluteString isEqualToString:@"about:blank"])) {
                return LoadDocument();
            }
            return [browser_ reload] != nil;
        case Command::STOP:    [browser_ stopLoading]; return true;
        case Command::BACK:    return [browser_ goBack] != nil;
        case Command::FORWARD: return [browser_ goForward] != nil;
        }
        return false;
    }

    /**
     * @brief Read the current document and navigation state.
     * @return Owned copy of the active WebKit state.
     */
    WebNavigationState GetNavigationState() const override {
        return {
            browser_.URL.absoluteString.UTF8String ?: "",
            browser_.title.UTF8String ?: "",
            static_cast<bool>(browser_.loading),
            static_cast<bool>(browser_.canGoBack),
            static_cast<bool>(browser_.canGoForward)};
    }

    /**
     * @brief Install the native bridge for navigation policy and events.
     * @param policy Portable permission callback.
     * @param observer Portable lifecycle receiver.
     */
    void SetNavigationCallbacks(NavigationPolicy policy, NavigationObserver observer) override {
        navigation_ = CreateAppKitWebNavigation(std::move(policy), std::move(observer));
        browser_.navigationDelegate = navigation_;
    }

    /**
     * @brief Evaluate script and serialize the result as a JSON value.
     * @param script Application-supplied UTF-8 script.
     * @param callback Main-thread result receiver.
     * @return True when the request was passed to the initialized browser.
     */
    bool EvaluateJavaScript(std::string_view script, ScriptCallback callback) override {
        auto* text = [[NSString alloc] initWithBytes:script.data()
                                              length:script.size()
                                            encoding:NSUTF8StringEncoding];
        if (!browser_ || !text) {
            return false;
        }
        [browser_
            evaluateJavaScript:text
             completionHandler:^(id result, NSError* error) {
               try {
                   if (error) {
                       callback(
                           std::nullopt,
                           error.localizedDescription.UTF8String ?: "JavaScript failed");
                       return;
                   }
                   NSError* jsonError = nil;
                   NSData*  json =
                       [NSJSONSerialization dataWithJSONObject:result ?: NSNull.null
                                                       options:NSJSONWritingFragmentsAllowed
                                                         error:&jsonError];
                   if (!json) {
                       callback(
                           std::nullopt,
                           jsonError.localizedDescription.UTF8String ?: "Result is not JSON");
                       return;
                   }
                   callback(std::string(static_cast<const char*>(json.bytes), json.length), {});
               } catch (...) {
                   /*
                    * The completion is invoked by WebKit, outside the C++ event dispatch.
                    */
               }
             }];
        return true;
    }

    /**
     * @brief Pass keyboard focus to WebKit's document.
     */
    void Focus() override {
        if (browser_ && !clip_.hidden && clip_.allowsInput) {
            [browser_.window makeFirstResponder:browser_];
        }
    }

    /**
     * @brief Disable WebKit input while allowing its current document to keep rendering.
     * @param enabled True when this view may receive native input.
     */
    void SetInputEnabled(bool enabled) override {
        if (clip_.allowsInput != enabled) {
            clip_.allowsInput  = enabled;
            NSResponder* focus = clip_.window.firstResponder;
            if (!enabled && [focus isKindOfClass:NSView.class] &&
                [(NSView*)focus isDescendantOf:clip_]) {
                [clip_.window makeFirstResponder:clip_.superview];
            }
        }
    }

    /**
     * @brief Blend the full web surface with the existing Skia layer under it.
     * @param opacity Fractional native view opacity.
     */
    void SetOpacity(float opacity) override {
        if (opacity_ != opacity) {
            opacity_            = opacity;
            browser_.alphaValue = opacity;
        }
    }

    /**
     * @brief Set the passive Skia raster displayed above the native browser.
     * @param image Borrowed immutable Skia image, or null to clear.
     * @param bounds Logical destination in the browser viewport.
     */
    void SetForeground(const SkImage* image, const SkRect& bounds) override {
        const auto contents = image && bounds.isFinite() && !bounds.isEmpty()
                                  ? CreateAppKitRasterImage(*image, false)
                                  : nullptr;
        if (!contents) {
            [foreground_ removeFromSuperview];
            foreground_ = nil;
            return;
        }
        if (!foreground_) {
            foreground_            = [[NXRWebForegroundView alloc] initWithFrame:NSZeroRect];
            foreground_.wantsLayer = YES;
            [clip_ addSubview:foreground_ positioned:NSWindowAbove relativeTo:browser_];
        }
        foreground_bounds_                = bounds;
        foreground_.layer.contentsGravity = kCAGravityResize;
        foreground_.layer.contents        = (__bridge id)contents;
        CGImageRelease(contents);
    }

    /**
     * @brief Read WebKit's current navigation progress estimate.
     * @return Fraction from zero to one.
     */
    std::optional<double> GetLoadProgress() const noexcept override {
        return browser_ ? std::optional<double>{[browser_ estimatedProgress]} : std::nullopt;
    }

private:

    /**
     * @brief Initialize WebKit using the latest native geometry and requested document.
     */
    void CreateBrowser() {
        auto* settings = [[WKWebViewConfiguration alloc] init];

        /*
         * Some sites send a reduced page to WebKit clients without a desktop product token.
         */
        settings.applicationNameForUserAgent = DesktopWebKitUserAgentSuffix();
        browser_ = [[WKWebView alloc] initWithFrame:page_frame_ configuration:settings];
        if (browser_) {
            browser_.alphaValue         = opacity_;
            browser_.navigationDelegate = navigation_;
            browser_.customUserAgent    = user_agent_;
            [clip_ addSubview:browser_ positioned:NSWindowBelow relativeTo:foreground_];
            LoadDocument();
        }
    }

    /**
     * @brief Navigate when both WebKit and the currently requested document are available.
     * @return True when WebKit started the requested navigation.
     */
    bool LoadDocument() {
        if (!browser_ || !document_) {
            return false;
        }
        if (html_) {
            return [browser_ loadHTMLString:document_ baseURL:nil] != nil;
        }
        auto* url = [NSURL URLWithString:document_];
        return url && [browser_ loadRequest:[NSURLRequest requestWithURL:url]] != nil;
    }

    /**
     * @brief Native clip for the intersection of the page and its Yoga ancestors.
     */
    NXRWebForegroundView* clip_ = nil;

    /**
     * @brief Browser and its platform-managed rendering and input process.
     */
    WKWebView* browser_ = nil;

    /**
     * @brief Strong navigation delegate because WKWebView keeps a weak reference to it.
     */
    id<WKNavigationDelegate> navigation_ = nil;

    /**
     * @brief Current override saved before browser creation.
     */
    NSString* user_agent_ = nil;

    /**
     * @brief Browser frame relative to the clipping view, also used during startup.
     */
    NSRect page_frame_ = NSZeroRect;

    /**
     * @brief Current opacity of the browser without the independent foreground.
     */
    float opacity_ = 1.f;

    /**
     * @brief Last URL or HTML received, including before WebKit is ready.
     */
    NSString* document_ = nil;

    /**
     * @brief True when the saved document is literal HTML.
     */
    bool html_ = false;

    /**
     * @brief Passive native image layer displayed after the webpage.
     */
    NXRWebForegroundView* foreground_ = nil;

    /**
     * @brief Image frame in the browser's top-left logical coordinate system.
     */
    SkRect foreground_bounds_ = SkRect::MakeEmpty();
};

}

/**
 * @brief Create an AppKit child using the system WebKit framework.
 * @param ready Initialization notification from the main queue.
 * @return Browser adapter, or null after the native window closed.
 */
std::shared_ptr<NativeWebView> AppKitWindow::CreateNativeWebView(
    NativeWebView::ReadyCallback ready) {
    if (!content_view_ || IsClosed()) {
        return {};
    }
    auto browser = std::make_shared<AppKitWebView>(content_view_);
    browser->Start(std::move(ready));
    return browser;
}

}
