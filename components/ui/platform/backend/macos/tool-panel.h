/**
 * @file tool-panel.h
 * @brief Defines the native AppKit utility panel used by desktop tool windows.
 */

#ifndef NXR_UI_PLATFORM_BACKEND_MACOS_TOOL_PANEL_H
#define NXR_UI_PLATFORM_BACKEND_MACOS_TOOL_PANEL_H

#import <AppKit/AppKit.h>

/**
 * @brief Auxiliary panel that can receive keyboard input with or without its title bar.
 */
@interface NXRToolPanel : NSPanel
@end

#endif
