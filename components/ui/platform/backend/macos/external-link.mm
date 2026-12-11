/**
 * @file external-link.mm
 * @brief Opens desktop links through the macOS default URI handler.
 */

#include "platform/external-link.h"

#import <AppKit/AppKit.h>

namespace XOS::UI::Detail {

/**
 * @brief Submit a validated link to Launch Services through NSWorkspace.
 * @param uri UTF-8 web or mail destination.
 * @return True when Launch Services accepts the request.
 */
bool OpenExternalLink(const std::string& uri) {
    @autoreleasepool {
        NSString* address = [[NSString alloc] initWithBytes:uri.data()
                                                     length:uri.size()
                                                   encoding:NSUTF8StringEncoding];
        NSURL*    url     = address ? [NSURL URLWithString:address] : nil;
        return url && [NSWorkspace.sharedWorkspace openURL:url];
    }
}

}
