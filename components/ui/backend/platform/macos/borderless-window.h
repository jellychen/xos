/**
 * @file borderless-window.h
 * @brief Enables AppKit keyboard focus for undecorated application windows.
 */

#ifndef NXR_UI_BACKEND_PLATFORM_MACOS_BORDERLESS_WINDOW_H
#define NXR_UI_BACKEND_PLATFORM_MACOS_BORDERLESS_WINDOW_H

#import <AppKit/AppKit.h>

#import "resize-delegate.h"

#import "desktop-window.h"

/**
 * @brief Borderless NSWindow that remains eligible for key and main status.
 */
@interface NXRBorderlessWindow : NXRDesktopWindow {
@private

    /**
     * @brief The renderer-owned shell fits its client against the full output rectangle.
     */
    BOOL uses_full_display_bounds_;
}

/**
 * @brief Let a renderer-owned window use the menu bar and dock regions for edge anchors.
 * @param enabled YES when the caller constrains the complete window to its output.
 */
- (void)SetUsesFullDisplayBounds:(BOOL)enabled;

@end

#endif
