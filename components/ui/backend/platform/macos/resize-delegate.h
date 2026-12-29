/**
 * @file resize-delegate.h
 * @brief Coordinate deferred resizing with an AppKit content view.
 */

#ifndef XOS_UI_BACKEND_PLATFORM_MACOS_RESIZE_DELEGATE_H
#define XOS_UI_BACKEND_PLATFORM_MACOS_RESIZE_DELEGATE_H

#import <AppKit/AppKit.h>

/**
 * @brief Let the drawing view defer live frame changes until the target pixels are ready.
 */
@protocol NXRResizeDelegate <NSWindowDelegate>
- (void)nxrBeginLiveResizeWithEvent:(NSEvent*)event;
- (BOOL)nxrQueueLiveFrame:(NSRect)frame;
@end

#endif  // XOS_UI_BACKEND_PLATFORM_MACOS_RESIZE_DELEGATE_H
