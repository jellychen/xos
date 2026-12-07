/**
 * @file web-drag.h
 * @brief Exchanges MIME items with browser DataTransfer events.
 */

#ifndef XOS_CLIPBOARD_WEB_DRAG_H
#define XOS_CLIPBOARD_WEB_DRAG_H

#include "clipboard.h"

#include <emscripten/val.h>

namespace XOS::Clipboard {

/**
 * @brief Read a browser drag offer during a drop event.
 * @param transfer Borrowed event.dataTransfer value.
 * @param mime Optional MIME format, or an empty name for the available formats.
 * @return Owned text and file representations, or a size or browser access error.
 * @details Browser paths stay private. When multiple dropped files share a MIME type,
 *          this single-item interface retains the first representation of that type.
 */
[[nodiscard]] ReadResult ReadDrop(const emscripten::val& transfer, std::string_view mime = {});

/**
 * @brief Offer MIME data synchronously during a browser dragstart event.
 * @param transfer Borrowed event.dataTransfer value.
 * @param data Borrowed portable MIME data.
 * @return Success or a browser access error.
 */
[[nodiscard]] std::error_code WriteDrag(const emscripten::val& transfer, const Data& data);

}  // namespace XOS::Clipboard

#endif  // XOS_CLIPBOARD_WEB_DRAG_H
