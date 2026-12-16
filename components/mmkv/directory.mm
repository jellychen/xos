/**
 * @file directory.mm
 * @brief Resolves Application Support inside the current Apple application container.
 */

#include "directory.h"

#import <Foundation/Foundation.h>

namespace XOS::MMKV::Detail {

/**
 * @brief Prefer a stable bundle identifier, with a fallback for command-line tools.
 * @return An owned path under Application Support, or an empty path on lookup failure.
 */
std::filesystem::path DefaultDirectory() {
    @autoreleasepool {
        /*
         * Foundation resolves the current sandbox. Copy the path before draining the pool.
         */
        NSURL* base = [NSFileManager.defaultManager URLsForDirectory:NSApplicationSupportDirectory
                                                           inDomains:NSUserDomainMask]
                          .firstObject;
        NSString* name = NSBundle.mainBundle.bundleIdentifier;
        if (!name.length) {
            name = NSBundle.mainBundle.executableURL.lastPathComponent;
        }
        if (!base || !name.length || !name.fileSystemRepresentation ||
            !base.fileSystemRepresentation) {
            return {};
        }

        /*
         * A malformed bundle identifier must not redirect writes outside Application Support.
         */
        const std::filesystem::path app(name.fileSystemRepresentation);
        if (app.has_parent_path() || app == "." || app == "..") {
            return {};
        }
        return std::filesystem::path(base.fileSystemRepresentation) / app / "mmkv";
    }
}

}  // namespace XOS::MMKV::Detail
