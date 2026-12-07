/**
 * @file tool-panel.mm
 * @brief Keeps AppKit tool panels available for keyboard input.
 */

#include "tool-panel.h"

@implementation NXRToolPanel

/**
 * @brief Permit interaction with editors and controls in the panel.
 * @return YES unless the panel is an auxiliary popup that keeps focus in its parent.
 */
- (BOOL)canBecomeKeyWindow {
    return (self.styleMask & NSWindowStyleMaskNonactivatingPanel) == 0;
}

/**
 * @brief Preserve the main application window when this panel receives focus.
 * @return NO for this auxiliary panel.
 */
- (BOOL)canBecomeMainWindow {
    return NO;
}

@end
