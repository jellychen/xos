/**
 * @file appkit-clipboard.h
 * @brief Translates bounded text to and from AppKit pasteboards.
 */

#ifndef NXR_UI_PLATFORM_BACKEND_MACOS_APPKIT_CLIPBOARD_H
#define NXR_UI_PLATFORM_BACKEND_MACOS_APPKIT_CLIPBOARD_H

#include <optional>
#include <string>
#include <string_view>

@class NSPasteboard;

namespace XOS::UI::Detail {

/**
 * @brief Publish UTF-16 plain text to an AppKit pasteboard.
 * @param board Native pasteboard borrowed for the duration of the call.
 * @param text Bounded, validated UTF-16 text without embedded NULs.
 * @return True when AppKit accepts the text.
 */
[[nodiscard]] bool WriteAppKitClipboard(NSPasteboard* board, std::u16string_view text);

/**
 * @brief Copy plain text from a native pasteboard.
 * @param board Native pasteboard borrowed for the duration of the call.
 * @return Bounded UTF-16 contents, or no value for an unavailable text type.
 */
[[nodiscard]] std::optional<std::u16string> ReadAppKitClipboard(NSPasteboard* board);

}

#endif
