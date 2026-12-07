/**
 * @file borderless-window.mm
 * @brief Keeps an undecorated AppKit window in the normal focus cycle.
 */

#include "borderless-window.h"

@implementation NXRBorderlessWindow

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
