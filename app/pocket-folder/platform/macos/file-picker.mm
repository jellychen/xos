/**
 * @file file-picker.mm
 * @brief Present macOS file panels on the exact window that requested a path.
 */

#include "../dialog.h"
#include <components/ui/platform/backend/macos/appkit-window.h>
#import <AppKit/AppKit.h>
#import <UniformTypeIdentifiers/UniformTypeIdentifiers.h>

namespace XOS::PocketFolder::Platform {

/**
 * @brief Present a file, directory or save sheet on the calling native window.
 * @param options Requested selection type, owner and suggested file name.
 * @param complete Receives the chosen path or cancellation after dismissal.
 * @return True if the sheet was started.
 */
bool ShowSystemPicker(
    const UI::FilePickerOptions&     options,
    UI::FilePickerWindow::Completion complete) {
    auto* owner = dynamic_cast<UI::Detail::AppKitWindow*>(options.window_.owner_.get());
    if (!owner || owner->IsClosed() || !complete || !NSThread.isMainThread) {
        return false;
    }
    NSWindow* parent = owner->NativeWindow();
    if (!parent || parent.attachedSheet) {
        return false;
    }
    NSSavePanel* panel = nil;
    if (options.mode_ == UI::FilePickerMode::SAVE_FILE) {
        panel                      = [NSSavePanel savePanel];
        panel.nameFieldStringValue = [NSString stringWithUTF8String:options.filename_.c_str()];
        panel.canCreateDirectories = YES;
    } else {
        NSOpenPanel* open            = [NSOpenPanel openPanel];
        const bool   directory       = options.mode_ == UI::FilePickerMode::OPEN_DIRECTORY;
        open.canChooseDirectories    = directory;
        open.canChooseFiles          = !directory;
        open.canCreateDirectories    = directory;
        open.allowsMultipleSelection = NO;
        panel                        = open;
    }
    if (!panel) {
        return false;
    }
    if (!options.extensions_.empty()) {
        NSMutableArray<NSString*>* extensions = [NSMutableArray array];
        for (const auto& suffix : options.extensions_) {
            if (NSString* name = [NSString stringWithUTF8String:suffix.c_str()]) {
                [extensions addObject:name];
            }
        }
        if (@available(macOS 11.0, *)) {
            NSMutableArray<UTType*>* types = [NSMutableArray array];
            for (NSString* name in extensions) {
                if (UTType* type = [UTType typeWithFilenameExtension:name]) {
                    [types addObject:type];
                }
            }
            if (!types.count) {
                return false;
            }
            panel.allowedContentTypes = types;
        } else {
            panel.allowedFileTypes = extensions;
        }
        panel.allowsOtherFileTypes = NO;
    }
    panel.message = [NSString stringWithUTF8String:options.window_.title_.c_str()];
    if (!options.directory_.empty()) {
        panel.directoryURL = [NSURL fileURLWithFileSystemRepresentation:options.directory_.c_str()
                                                            isDirectory:YES
                                                          relativeToURL:nil];
    }
    __weak NSSavePanel* weak = panel;
    [panel beginSheetModalForWindow:parent
                  completionHandler:^(NSModalResponse response) {
                    NSURL* url = response == NSModalResponseOK ? weak.URL : nil;
                    if (url.isFileURL && url.fileSystemRepresentation) {
                        complete(
                            std::vector<std::filesystem::path>{
                                std::filesystem::path(url.fileSystemRepresentation)});
                    } else {
                        complete(std::nullopt);
                    }
                  }];
    return true;
}

}  // namespace XOS::PocketFolder::Platform
