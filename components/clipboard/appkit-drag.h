/**
 * @file appkit-drag.h
 * @brief Connects portable clipboard data to an AppKit window's native drag events.
 */

#ifndef XOS_CLIPBOARD_APPKIT_DRAG_H
#define XOS_CLIPBOARD_APPKIT_DRAG_H

#include "clipboard.h"

#import <AppKit/AppKit.h>

namespace XOS::Clipboard {

/**
 * @brief Register a view for standard text, HTML, image, and URI drop types.
 * @param view Borrowed AppKit destination view implementing NSDraggingDestination.
 */
void RegisterDropTypes(NSView* view);

/**
 * @brief Read an incoming drop from the AppKit drag context.
 * @param drag Borrowed native drag information inside performDragOperation.
 * @param mime Optional lowercase MIME format to read.
 * @return Owned data or a native access error.
 */
[[nodiscard]] ReadResult ReadDrop(id<NSDraggingInfo> drag, std::string_view mime = {});

/**
 * @brief Start a drag from the view handling the current native mouse gesture.
 * @param view Borrowed AppKit source view.
 * @param event Borrowed mouse event authorizing the drag.
 * @param data Borrowed representations, copied before returning.
 * @param operations Native actions the source allows at the destination.
 * @return The active AppKit session, or nil for an invalid source or payload.
 */
[[nodiscard]] NSDraggingSession* BeginDrag(
    NSView*         view,
    NSEvent*        event,
    const Data&     data,
    NSDragOperation operations = NSDragOperationCopy);

}  // namespace XOS::Clipboard

#endif  // XOS_CLIPBOARD_APPKIT_DRAG_H
