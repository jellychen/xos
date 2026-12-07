/**
 * @file borderless-window.h
 * @brief Enables AppKit keyboard focus for undecorated application windows.
 */

#ifndef NXR_UI_PLATFORM_BACKEND_MACOS_BORDERLESS_WINDOW_H
#define NXR_UI_PLATFORM_BACKEND_MACOS_BORDERLESS_WINDOW_H

#import <AppKit/AppKit.h>

/**
 * @brief Borderless NSWindow that remains eligible for key and main status.
 */
@interface NXRBorderlessWindow : NSWindow
@end

#endif
