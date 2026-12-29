/**
 * @file desktop-window.h
 * @brief Share the desktop window base between decorated and borderless AppKit windows.
 */

#ifndef XOS_UI_BACKEND_PLATFORM_MACOS_DESKTOP_WINDOW_H
#define XOS_UI_BACKEND_PLATFORM_MACOS_DESKTOP_WINDOW_H

#import <AppKit/AppKit.h>

/**
 * @brief Base window handling deferred live resize on the AppKit thread.
 */
@interface NXRDesktopWindow : NSWindow
@end

#endif  // XOS_UI_BACKEND_PLATFORM_MACOS_DESKTOP_WINDOW_H
