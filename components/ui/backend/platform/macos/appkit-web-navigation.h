/**
 * @file appkit-web-navigation.h
 * @brief Connects the browser's portable navigation protocol to WKNavigationDelegate.
 */

#ifndef NXR_UI_BACKEND_PLATFORM_MACOS_APPKIT_WEB_NAVIGATION_H
#define NXR_UI_BACKEND_PLATFORM_MACOS_APPKIT_WEB_NAVIGATION_H

#include "../../native-web-view.h"

#import <WebKit/WebKit.h>

namespace XOS::UI::Detail {

/**
 * @brief Create a delegate retained by the native browser adapter.
 * @param policy Top-level navigation permission callback.
 * @param observer Navigation lifecycle callback.
 * @return AppKit navigation delegate.
 */
[[nodiscard]] id<WKNavigationDelegate> CreateAppKitWebNavigation(
    NativeWebView::NavigationPolicy   policy,
    NativeWebView::NavigationObserver observer);

}

#endif
