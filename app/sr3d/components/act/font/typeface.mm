/**
 * @file typeface.mm
 * @brief Resolve collection members through Core Text, including dormant language assets.
 */
#include "typeface.h"
#include "include/ports/SkTypeface_mac.h"
#import <Foundation/Foundation.h>

namespace XOS::Sr3d::Detail {

sk_sp<SkTypeface> LoadTypeface(Face face) {
    @autoreleasepool {
        NSURL*   url = [NSURL fileURLWithFileSystemRepresentation:face->path_.c_str()
                                                    isDirectory:NO
                                                  relativeToURL:nil];
        NSArray* fonts =
            CFBridgingRelease(CTFontManagerCreateFontDescriptorsFromURL((__bridge CFURLRef)url));
        // Core Text may reorder a collection or omit a hidden member.
        NSString* name = [NSString stringWithUTF8String:face->postscript_name_.c_str()];
        for (NSUInteger i = 0; i < fonts.count; ++i) {
            auto descriptor = (__bridge CTFontDescriptorRef)fonts[i];
            if (name.length) {
                NSString* candidate = CFBridgingRelease(
                    CTFontDescriptorCopyAttribute(descriptor, kCTFontNameAttribute));
                if (![name isEqualToString:candidate]) {
                    continue;
                }
            } else if (i != face->index_) {
                continue;
            }
            CTFontRef font = CTFontCreateWithFontDescriptor(descriptor, 0, nullptr);
            if (!font) {
                return nullptr;
            }
            auto result = SkMakeTypefaceFromCTFont(font);
            CFRelease(font);
            return result;
        }
        return nullptr;
    }
}

}
