/**
 * @file files.mm
 * @brief Discovers file-backed Core Text fonts visible to this process.
 */

#include "../files.h"

#import <CoreText/CoreText.h>
#import <Foundation/Foundation.h>
#import <TargetConditionals.h>

namespace XOS::SystemFonts::Detail {

namespace {

/**
 * @brief Copies the native path while the framework still owns its URL storage.
 * @param files Candidate set under construction.
 * @param url Borrowed file URL, possibly nil for a memory-backed descriptor.
 * @throws std::bad_alloc If path storage cannot be allocated.
 */
void AddURL(Files& files, NSURL* url) {
    /*
     * Remote assets and non-file providers have no directly readable local path.
     */
    const auto* path = url.isFileURL ? url.fileSystemRepresentation : nullptr;
    if (path && path[0] == '/') {
        files.emplace(path);
    }
}

}

/**
 * @brief Collects local URLs without registering fonts or downloading assets.
 * @return Owned paths independent of the temporary Core Text objects.
 * @throws std::bad_alloc If path storage cannot be allocated.
 */
Files Discover() {
    /*
     * Discovery may run on a plain C++ worker thread without an outer autorelease pool.
     */
    Files files;
    @autoreleasepool {
#if TARGET_OS_OSX
        /*
         * macOS can enumerate distinct URLs directly. Include hidden system UI faces as well.
         * ARC releases the transferred array when enumeration finishes.
         */
        NSArray<NSURL*>* urls = CFBridgingRelease(CTFontManagerCopyAvailableFontURLs());
        for (NSURL* url in urls) {
            AddURL(files, url);
        }

        /*
         * A headless process may receive only reserved UI variants from Core Text.
         * Include installed language assets without traversing unrelated system assets.
         */
        NSURL* assets = [NSURL fileURLWithPath:@"/System/Library/AssetsV2" isDirectory:YES];
        NSArray<NSURL*>* folders = [[NSFileManager defaultManager] contentsOfDirectoryAtURL:assets
                                                                 includingPropertiesForKeys:nil
                                                                                    options:0
                                                                                      error:nil];
        for (NSURL* folder in folders) {
            if ([folder.lastPathComponent hasPrefix:@"com_apple_MobileAsset_Font"] &&
                folder.fileSystemRepresentation) {
                Scan(files, folder.fileSystemRepresentation);
            }
        }

        /*
         * Include the machine and per-user font folders even with no active GUI session.
         */
        NSString* userFonts = [NSHomeDirectory() stringByAppendingPathComponent:@"Library/Fonts"];
        Scan(files, "/Library/Fonts");
        if (userFonts.fileSystemRepresentation) {
            Scan(files, userFonts.fileSystemRepresentation);
        }
#else
        /*
         * Mobile SDKs expose URLs through descriptors. ARC owns the transferred array
         * and each copied attribute after the temporary collection is released.
         */
        CTFontCollectionRef collection = CTFontCollectionCreateFromAvailableFonts(nullptr);
        if (collection) {
            NSArray* descriptors =
                CFBridgingRelease(CTFontCollectionCreateMatchingFontDescriptors(collection));
            CFRelease(collection);
            for (id descriptor in descriptors) {
                /*
                 * Descriptors for collection members can refer to the same physical file.
                 */
                NSURL* url = CFBridgingRelease(CTFontDescriptorCopyAttribute(
                    (__bridge CTFontDescriptorRef)descriptor, kCTFontURLAttribute));
                AddURL(files, url);
            }
        }
#endif
        Scan(files, "/System/Library/Fonts");
    }
    return files;
}

}
