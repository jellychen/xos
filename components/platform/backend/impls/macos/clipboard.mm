/**
 * @file clipboard.mm
 * @brief Reads and writes the macOS general pasteboard.
 */

#include "../../peripheral-native.h"
#include "../../apple-system.h"

#import <AppKit/AppKit.h>

#include <mutex>

namespace XOS::Platform::Internal {
namespace {

// Serialize writes from the backend so clearing and publishing happen together.
std::mutex clipboard_mutex;

}  // namespace

/**
 * @brief Reads the pasteboard revision without requesting its contents.
 * @return The AppKit revision for the general pasteboard.
 */
Result<ClipboardStatus> ReadNativeClipboardStatus() {
    @autoreleasepool {
        NSPasteboard* board = NSPasteboard.generalPasteboard;
        if (!board) {
            return Unavailable("The macOS pasteboard is unavailable");
        }
        return ClipboardStatus{static_cast<std::uint64_t>(board.changeCount)};
    }
}

/**
 * @brief Retrieves the first plain-text pasteboard item.
 * @return Bounded UTF-8 text or an empty optional if the platform exposes none.
 */
Result<std::optional<std::string>> ReadNativeClipboardText() {
    @autoreleasepool {
        std::lock_guard lock(clipboard_mutex);
        NSPasteboard*   board = NSPasteboard.generalPasteboard;
        if (!board) {
            return Unavailable("The macOS pasteboard is unavailable");
        }
        NSString* text = [board stringForType:NSPasteboardTypeString];
        if (!text) {
            return std::nullopt;
        }
        if ([text lengthOfBytesUsingEncoding:NSUTF8StringEncoding] > kClipboardTextLimit) {
            return Unavailable("Clipboard text exceeds 64 KiB");
        }
        NSData* bytes = [text dataUsingEncoding:NSUTF8StringEncoding];
        if (!bytes) {
            return Unavailable("macOS could not encode clipboard text as UTF-8");
        }
        return bytes.length ? std::string(static_cast<const char*>(bytes.bytes), bytes.length)
                            : std::string{};
    }
}

/**
 * @brief Replaces pasteboard contents with a prepared plain-text item.
 * @param text Validated UTF-8 text supplied by the application.
 * @return Success if the general pasteboard accepted the item.
 */
ActionResult WriteNativeClipboardText(std::string_view text) {
    @autoreleasepool {
        NSPasteboardItem* item  = [NSPasteboardItem new];
        NSString*         value = text.empty() ? @"" : AppleString(text);
        if (!value || ![item setString:value forType:NSPasteboardTypeString]) {
            return Unavailable("macOS could not prepare clipboard text");
        }
        std::lock_guard lock(clipboard_mutex);
        NSPasteboard*   board = NSPasteboard.generalPasteboard;
        [board clearContents];
        return [board writeObjects:@[ item ]]
                   ? ActionResult(std::monostate{})
                   : ActionResult(Unavailable("macOS did not write the clipboard"));
    }
}

}  // namespace XOS::Platform::Internal
