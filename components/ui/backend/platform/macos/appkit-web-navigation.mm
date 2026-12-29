/**
 * @file appkit-web-navigation.mm
 * @brief Translates WKNavigationDelegate callbacks into the shared browser protocol.
 */

#include "appkit-web-navigation.h"

using XOS::UI::WebNavigationPhase;
using XOS::UI::Detail::NativeWebView;

/**
 * @brief Owns the policy and lifecycle closures for one embedded WebKit view.
 */
@interface NXRWebNavigation : NSObject <WKNavigationDelegate> {
@public

    /**
     * @brief Synchronous decision for top-level navigation requests.
     */
    NativeWebView::NavigationPolicy policy_;

    /**
     * @brief Receiver for reported navigation milestones.
     */
    NativeWebView::NavigationObserver observer_;

    /**
     * @brief Most recent allowed provisional URL, before WebKit updates its committed URL.
     */
    NSString* pending_url_;
}
@end

@implementation NXRWebNavigation

/**
 * @brief Allow or cancel top-level requests using the portable synchronous policy.
 * @param view Browser requesting navigation.
 * @param action Request and target frame.
 * @param decision Required WebKit decision block.
 */
- (void)webView:(WKWebView*)view
    decidePolicyForNavigationAction:(WKNavigationAction*)action
                    decisionHandler:(void (^)(WKNavigationActionPolicy))decision {
    static_cast<void>(view);
    const bool main    = !action.targetFrame || action.targetFrame.mainFrame;
    NSString*  url     = action.request.URL.absoluteString;
    bool       allowed = true;
    try {
        allowed = !main || !policy_ || policy_(url.UTF8String ?: "");
    } catch (...) {
        allowed = false;
    }
    if (main && allowed) {
        pending_url_ = url;
    }
    decision(allowed ? WKNavigationActionPolicyAllow : WKNavigationActionPolicyCancel);
}

/**
 * @brief Report the start of provisional main-frame loading.
 * @param view Browser loading the document.
 * @param navigation Native navigation identity.
 */
- (void)webView:(WKWebView*)view didStartProvisionalNavigation:(WKNavigation*)navigation {
    static_cast<void>(navigation);
    [self Report:WebNavigationPhase::STARTED url:pending_url_ ?: view.URL.absoluteString error:nil];
}

/**
 * @brief Report successful main-frame navigation.
 * @param view Browser containing the committed document.
 * @param navigation Native navigation identity.
 */
- (void)webView:(WKWebView*)view didFinishNavigation:(WKNavigation*)navigation {
    static_cast<void>(navigation);
    [self Report:WebNavigationPhase::FINISHED url:view.URL.absoluteString error:nil];
}

/**
 * @brief Report a failure that occurred while navigating the main frame.
 * @param view Browser receiving the navigation error.
 * @param navigation Failed native navigation.
 * @param error Native error information.
 */
- (void)webView:(WKWebView*)view
    didFailNavigation:(WKNavigation*)navigation
            withError:(NSError*)error {
    static_cast<void>(navigation);
    NSString* failed = error.userInfo[NSURLErrorFailingURLStringErrorKey];
    [self Report:WebNavigationPhase::FAILED url:failed ?: view.URL.absoluteString error:error];
}

/**
 * @brief Report a failure that occurred before the main-frame document committed.
 * @param view Browser receiving the navigation error.
 * @param navigation Failed native navigation.
 * @param error Native error information.
 */
- (void)webView:(WKWebView*)view
    didFailProvisionalNavigation:(WKNavigation*)navigation
                       withError:(NSError*)error {
    static_cast<void>(navigation);
    NSString* failed = error.userInfo[NSURLErrorFailingURLStringErrorKey];
    [self Report:WebNavigationPhase::FAILED
             url:failed ?: pending_url_ ?: view.URL.absoluteString
           error:error];
}

/**
 * @brief Deliver a navigation milestone without unwinding across AppKit.
 * @param phase Navigation milestone.
 * @param url Native URL string, when known.
 * @param error UIKit-style native error object, or nil on success.
 */
- (void)Report:(WebNavigationPhase)phase url:(NSString*)url error:(NSError*)error {
    if (observer_) {
        try {
            observer_(phase, url.UTF8String ?: "", error.localizedDescription.UTF8String ?: "");
        } catch (...) {
            /*
             * Native callbacks cannot propagate a C++ exception.
             */
        }
    }
}

@end

namespace XOS::UI::Detail {

/**
 * @brief Create a native delegate with the current portable callbacks.
 * @param policy Application navigation policy.
 * @param observer Application lifecycle receiver.
 * @return Retained WebKit navigation delegate.
 */
id<WKNavigationDelegate> CreateAppKitWebNavigation(
    NativeWebView::NavigationPolicy   policy,
    NativeWebView::NavigationObserver observer) {
    auto* delegate      = [[NXRWebNavigation alloc] init];
    delegate->policy_   = std::move(policy);
    delegate->observer_ = std::move(observer);
    return delegate;
}

}
