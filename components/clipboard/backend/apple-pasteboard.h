/**
 * @file apple-pasteboard.h
 * @brief Shares AppKit pasteboard conversions with drag sessions.
 */

#ifndef XOS_CLIPBOARD_BACKEND_APPLE_PASTEBOARD_H
#define XOS_CLIPBOARD_BACKEND_APPLE_PASTEBOARD_H

#include "../clipboard.h"

#import <AppKit/AppKit.h>

namespace XOS::Clipboard::Detail {

/**
 * @brief Copy an AppKit clipboard or drag pasteboard into a portable item.
 * @param board Borrowed AppKit pasteboard.
 * @param mime Optional requested format.
 * @return Owned data or a native access error.
 */
[[nodiscard]] ReadResult ReadPasteboard(NSPasteboard* board, std::string_view mime);

/**
 * @brief Prepare native pasteboard items before transferring ownership to the OS.
 * @param data Borrowed MIME item.
 * @return AppKit items or nil if a representation cannot be prepared.
 */
[[nodiscard]] NSArray<NSPasteboardItem*>* MakePasteboardItems(const Data& data);

}  // namespace XOS::Clipboard::Detail

#endif  // XOS_CLIPBOARD_BACKEND_APPLE_PASTEBOARD_H
