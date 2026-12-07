/**
 * @file uikit-drag.h
 * @brief Attaches native drag and drop interactions to UIKit views.
 */

#ifndef XOS_CLIPBOARD_UIKIT_DRAG_H
#define XOS_CLIPBOARD_UIKIT_DRAG_H

#include "clipboard.h"

#import <UIKit/UIKit.h>

#include <functional>

namespace XOS::Clipboard {

/**
 * @brief Delivers the asynchronous result and original view-local drop position.
 */
using DropHandler = std::function<void(ReadResult, CGPoint)>;

/**
 * @brief Register the view as a copy-only UIKit drag source.
 * @param view Borrowed source view on the main thread.
 * @param data Portable data copied into the interaction before returning.
 * @return Interaction retained by the view, or nil when no native offer was created.
 */
[[nodiscard]] UIDragInteraction* RegisterDragSource(UIView* view, const Data& data);

/**
 * @brief Register a UIKit drop receiver for text, HTML, and PNG.
 * @param view Borrowed destination view on the main thread.
 * @param handler Completion callback moved into the interaction.
 * @return Interaction retained by the view, or nil for invalid input.
 */
[[nodiscard]] UIDropInteraction* RegisterDropTarget(UIView* view, DropHandler handler);

}  // namespace XOS::Clipboard

#endif  // XOS_CLIPBOARD_UIKIT_DRAG_H
