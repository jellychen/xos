/**
 * @file macos.mm
 * @brief Uses AppKit's open panel with literal, compound filename filters.
 */

#include "native.h"

#include <utility>

#import <AppKit/AppKit.h>

/**
 * @brief Borrow the active request while the modal panel holds a weak delegate reference.
 * @details Literal matching keeps custom suffixes independent of the system type registry.
 */
@interface NXRFileSelectorFilter : NSObject <NSOpenSavePanelDelegate> {
@public
    /**
     * @brief Valid only from delegate installation through modal dismissal.
     */
    const XOS::FileSelector::Options* options_;
}
@end

@implementation NXRFileSelectorFilter

/**
 * @brief Keep directories navigable and disable filenames outside the requested set.
 * @param panel AppKit panel currently enumerating entries.
 * @param url File URL borrowed for this delegate call.
 * @return YES for a directory or a matching filename.
 */
- (BOOL)panel:(id)panel shouldEnableURL:(NSURL*)url {
    /*
     * Resolve obvious directories and matching names before asking for file metadata.
     */
    if (url.hasDirectoryPath) {
        return YES;
    }

    /*
     * Keep the filename alive while comparing its borrowed UTF-8 representation.
     */
    NSString*   component = url.lastPathComponent;
    const char* name      = component.UTF8String;
    if (name && XOS::FileSelector::Detail::Matches(name, options_->extensions_)) {
        return YES;
    }

    /*
     * A directory URL can lack a trailing slash. Use the resource cache for these entries.
     */
    NSNumber* directory = nil;
    return [url getResourceValue:&directory forKey:NSURLIsDirectoryKey error:nil] &&
           directory.boolValue;
}

@end

namespace XOS::FileSelector::Detail {

/**
 * @brief Run an application-modal panel on the AppKit main thread.
 * @param mode File, multiple files or one directory.
 * @param options Validated settings borrowed for the modal session.
 * @return Owned filesystem paths, cancellation or an AppKit context error.
 * @throws std::bad_alloc If result storage cannot be allocated.
 */
Selection SelectNative(Mode mode, const Options& options) {
    @autoreleasepool {
        if (!NSThread.isMainThread) {
            return Fail(std::errc::operation_not_permitted);
        }

        /*
         * Initialize AppKit for command-line hosts as well as existing GUI applications.
         */
        [NSApplication sharedApplication];
        NSOpenPanel* panel            = NSOpenPanel.openPanel;
        panel.canChooseFiles          = mode != Mode::FOLDER;
        panel.canChooseDirectories    = mode == Mode::FOLDER;
        panel.allowsMultipleSelection = mode == Mode::FILES;
        if (!options.title_.empty()) {
            panel.message = [NSString stringWithUTF8String:options.title_.c_str()];
        }
        if (!options.initial_directory_.empty()) {
            panel.directoryURL =
                [NSURL fileURLWithFileSystemRepresentation:options.initial_directory_.c_str()
                                               isDirectory:YES
                                             relativeToURL:nil];
        }

        /*
         * The panel does not retain its delegate. ARC must keep it alive until runModal returns.
         */
        __attribute__((objc_precise_lifetime)) NXRFileSelectorFilter* filter = nil;
        if (!options.extensions_.empty()) {
            filter           = [NXRFileSelectorFilter new];
            filter->options_ = &options;
            panel.delegate   = filter;
        }

        /*
         * Detach before releasing the borrowed options, even on cancellation.
         */
        const auto response = [panel runModal];
        panel.delegate      = nil;
        if (response != NSModalResponseOK) {
            return Fail(
                response == NSModalResponseCancel ? std::errc::operation_canceled
                                                  : std::errc::io_error);
        }

        /*
         * Consume the panel's snapshot while its URLs and filesystem representations are live.
         */
        NSArray<NSURL*>*                   urls = panel.URLs;
        std::vector<std::filesystem::path> paths;
        paths.reserve(urls.count);
        for (NSURL* url in urls) {
            /*
             * File providers must supply a local representation for every selected item.
             */
            const char* path = url.isFileURL ? url.fileSystemRepresentation : nullptr;
            if (!path) {
                return Fail(std::errc::io_error);
            }
            paths.emplace_back(path);
        }
        return Selection::Success(std::move(paths));
    }
}

}
