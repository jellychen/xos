/**
 * @file borderless-window.mm
 * @brief Keeps an undecorated AppKit window in the normal focus cycle.
 */

#include "borderless-window.h"

@implementation NXRDesktopWindow {
    /**
     * @brief Whether AppKit is performing a system window transition.
     */
    BOOL native_animation_;
}

/*
 * AppKit can reenter either frame setter while running its own zoom animation.
 */
- (void)zoom:(id)sender {
    const BOOL previous = native_animation_;
    native_animation_   = YES;
    [super zoom:sender];
    native_animation_ = previous;
}

- (BOOL)nxrDeferFrame:(NSRect)frame {
    if (native_animation_) {
        return NO;
    }
    id<NXRResizeDelegate> delegate = (id<NXRResizeDelegate>)self.delegate;
    return [delegate respondsToSelector:@selector(nxrQueueLiveFrame:)] &&
           [delegate nxrQueueLiveFrame:frame];
}

- (void)setFrame:(NSRect)frame display:(BOOL)display {
    if (![self nxrDeferFrame:frame]) {
        [super setFrame:frame display:display];
    }
}

- (void)setFrame:(NSRect)frame display:(BOOL)display animate:(BOOL)animate {
    if (!animate && [self nxrDeferFrame:frame]) {
        return;
    }
    const BOOL previous = native_animation_;
    native_animation_   = previous || animate;
    [super setFrame:frame display:display animate:animate];
    native_animation_ = previous;
}

@end

@implementation NXRBorderlessWindow

/**
 * @brief Select the coordinate policy before the first programmatic placement.
 * @param enabled YES when the renderer shell supplies a fully fitted frame.
 */
- (void)SetUsesFullDisplayBounds:(BOOL)enabled {
    uses_full_display_bounds_ = enabled;
}

/**
 * @brief Preserve the shell's full-display anchor when AppKit constrains programmatic moves.
 * @param frame Proposed window rectangle in AppKit screen points.
 * @param screen Destination screen selected by AppKit.
 * @return The fitted shell rectangle or AppKit's normal application-window placement.
 */
- (NSRect)constrainFrameRect:(NSRect)frame toScreen:(NSScreen*)screen {
    if (uses_full_display_bounds_) {
        return frame;
    }
    return [super constrainFrameRect:frame toScreen:screen];
}

/**
 * @brief Permit keyboard input for a borderless window.
 * @return YES even without the standard title bar.
 */
- (BOOL)canBecomeKeyWindow {
    return YES;
}

/**
 * @brief Permit the window to serve as the regular main window.
 * @return YES for this application window.
 */
- (BOOL)canBecomeMainWindow {
    return YES;
}

@end
