/**
 * @file harmony-drag.h
 * @brief Bridges ArkUI drag events to the portable clipboard data model.
 */

#ifndef XOS_CLIPBOARD_HARMONY_DRAG_H
#define XOS_CLIPBOARD_HARMONY_DRAG_H

#include "clipboard.h"

struct ArkUI_DragEvent;

namespace XOS::Clipboard {

/**
 * @brief Read text or HTML during an ArkUI drop callback.
 * @param event Borrowed event from the current native drop callback on the UI thread.
 * @param mime Optional portable MIME name.
 * @return Owned data or an error reported by ArkUI or UDMF.
 */
[[nodiscard]] ReadResult ReadDrop(ArkUI_DragEvent* event, std::string_view mime = {});

/**
 * @brief Publish text or HTML during an ArkUI drag-start callback.
 * @param event Borrowed event from the current native drag-start callback on the UI thread.
 * @param data Borrowed portable data copied into the native drag offer.
 * @return Success, or an error if the event or format was rejected.
 */
[[nodiscard]] std::error_code WriteDrag(ArkUI_DragEvent* event, const Data& data);

}  // namespace XOS::Clipboard

#endif  // XOS_CLIPBOARD_HARMONY_DRAG_H
