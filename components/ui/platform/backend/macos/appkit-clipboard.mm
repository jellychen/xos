/**
 * @file appkit-clipboard.mm
 * @brief Implements native text clipboard access through AppKit.
 */

#include "appkit-clipboard.h"

#include "platform/clipboard.h"

#import <AppKit/AppKit.h>

namespace XOS::UI::Detail {

/**
 * @brief Publish an eagerly copied text representation.
 * @param board Pasteboard receiving the text.
 * @param text Borrowed validated UTF-16 code units.
 * @return True when the pasteboard receives the text.
 */
bool WriteAppKitClipboard(NSPasteboard* board, std::u16string_view text) {
    @autoreleasepool {
        auto* string =
            [[NSString alloc] initWithCharacters:reinterpret_cast<const unichar*>(text.data())
                                          length:text.size()];
        if (!string || !board) {
            return false;
        }
        [board clearContents];
        return [board setString:string forType:NSPasteboardTypeString];
    }
}

/**
 * @brief Read and bound the native text item before converting it to C++.
 * @param board Native pasteboard to read.
 * @return Owned UTF-16 text or no value if missing or too large.
 */
std::optional<std::u16string> ReadAppKitClipboard(NSPasteboard* board) {
    @autoreleasepool {
        NSString* string = [board stringForType:NSPasteboardTypeString];
        if (!string || string.length > kClipboardTextLimit) {
            return {};
        }
        std::u16string text(string.length, u'\0');
        if (!text.empty()) {
            [string getCharacters:reinterpret_cast<unichar*>(text.data())
                            range:NSMakeRange(0, string.length)];
        }
        return text;
    }
}

}
