/**
 * @file uikit.mm
 * @brief Presents the system document browser and scopes file access to result delivery.
 */

#include "native.h"
#include "../../../common/functional/scope-exit.h"

#include <utility>

#import <UIKit/UIKit.h>
#import <UniformTypeIdentifiers/UniformTypeIdentifiers.h>
#import <objc/runtime.h>

/**
 * @brief Receive exactly one result from a document browser retained by UIKit.
 * @details The picker owns this delegate by association. The delegate never retains the picker.
 */
@interface NXRDocumentSelection
    : NSObject <UIDocumentPickerDelegate, UIAdaptivePresentationControllerDelegate> {
@public
    /**
     * @brief Owned receiver consumed by the first terminal delegate event.
     */
    XOS::FileSelector::Completion complete_;
}
@end

@implementation NXRDocumentSelection

/**
 * @brief Deliver local paths while the document provider's security scopes are open.
 * @param controller Borrowed system document browser.
 * @param urls Selected file URLs borrowed for this delegate invocation.
 */
- (void)documentPicker:(UIDocumentPickerViewController*)controller
    didPickDocumentsAtURLs:(NSArray<NSURL*>*)urls {
    using namespace XOS::FileSelector;

    /*
     * Dismissal can follow selection. Drain the callback before entering application code.
     */
    auto done = std::exchange(complete_, {});
    if (!done) {
        return;
    }

    /*
     * Some sandbox-local URLs need no scope. Balance only successful acquisitions.
     */
    NSMutableArray<NSURL*>* acquired = [NSMutableArray arrayWithCapacity:urls.count];
    XOS::Common::ScopeExit  release([acquired]() noexcept {
        for (NSURL* url in acquired) {
            [url stopAccessingSecurityScopedResource];
        }
    });

    /*
     * Preserve selection order and fail the entire batch on a non-file URL.
     */
    std::vector<std::filesystem::path> paths;
    paths.reserve(urls.count);
    for (NSURL* url in urls) {
        const char* path = url.isFileURL ? url.fileSystemRepresentation : nullptr;
        if (!path) {
            done(Detail::Fail(std::errc::io_error));
            return;
        }
        if ([url startAccessingSecurityScopedResource]) {
            [acquired addObject:url];
        }
        paths.emplace_back(path);
    }
    done(Selection::Success(std::move(paths)));
}

/**
 * @brief Complete a cancelled picker unless selection already completed.
 * @param controller Borrowed document browser.
 */
- (void)documentPickerWasCancelled:(UIDocumentPickerViewController*)controller {
    if (auto done = std::exchange(complete_, {})) {
        done(XOS::FileSelector::Detail::Fail(std::errc::operation_canceled));
    }
}

/**
 * @brief Handle a swipe dismissal without a separate cancel event.
 * @param presentationController System presentation being dismissed.
 */
- (void)presentationControllerDidDismiss:(UIPresentationController*)presentationController {
    [self documentPickerWasCancelled:(UIDocumentPickerViewController*)
                                         presentationController.presentedViewController];
}

@end

namespace XOS::FileSelector::Detail {
namespace {

/**
 * @brief Locate a visible presenter without retaining application windows.
 * @return The top controller of a foreground key window, or nil without a visible scene.
 */
UIViewController* Presenter() API_AVAILABLE(ios(14.0)) {
    for (UIScene* scene in UIApplication.sharedApplication.connectedScenes) {
        if (scene.activationState != UISceneActivationStateForegroundActive ||
            ![scene isKindOfClass:UIWindowScene.class]) {
            continue;
        }

        /*
         * Follow the presentation chain only in an active window scene.
         */
        for (UIWindow* window in ((UIWindowScene*)scene).windows) {
            if (!window.isKeyWindow) {
                continue;
            }
            UIViewController* current = window.rootViewController;
            while (current.presentedViewController) {
                current = current.presentedViewController;
            }
            return current;
        }
    }
    return nil;
}

/**
 * @brief Translate suffixes to document provider types, retaining exact checks in C++.
 * @param mode Requested file or folder selection.
 * @param options Borrowed settings with validated suffixes.
 * @return ARC-managed type list. Unknown file types use the general data type.
 */
NSArray<UTType*>* ContentTypes(Mode mode, const Options& options) API_AVAILABLE(ios(14.0)) {
    if (mode == Mode::FOLDER) {
        return @[ UTTypeFolder ];
    }

    /*
     * Providers understand the final extension only. The shared layer verifies compound tails.
     */
    NSMutableArray<UTType*>* types = [NSMutableArray array];
    for (const auto& extension : options.extensions_) {
        const auto suffix = Suffix(extension);
        const auto tail   = suffix.substr(suffix.rfind('.') + 1);
        NSString*  name   = [NSString stringWithUTF8String:tail.data()];
        UTType*    type   = [UTType typeWithFilenameExtension:name.lowercaseString];
        if (!type || type.dynamic) {
            return @[ UTTypeData ];
        }
        [types addObject:type];
    }
    return types.count ? types : @[ UTTypeData ];
}

}

/**
 * @brief Present the document browser from a visible scene without blocking UIKit.
 * @param mode Validated item type and count.
 * @param options Settings borrowed until presentation starts.
 * @param complete Receiver transferred to the picker delegate.
 * @throws std::bad_alloc If delegate state cannot be allocated.
 */
void PresentNative(Mode mode, const Options& options, Completion complete) {
    if (!NSThread.isMainThread) {
        complete(Fail(std::errc::operation_not_permitted));
        return;
    }
    if (@available(iOS 14.0, *)) {
        /*
         * A disappearing controller or another picker cannot present this request reliably.
         */
        UIViewController* presenter = Presenter();
        if (!presenter.view.window || presenter.isBeingDismissed || presenter.isBeingPresented ||
            [presenter isKindOfClass:UIDocumentPickerViewController.class]) {
            complete(Fail(std::errc::device_or_resource_busy));
            return;
        }

        /*
         * Open in place to avoid copying large documents or directory trees.
         */
        UIDocumentPickerViewController* picker = [[UIDocumentPickerViewController alloc]
            initForOpeningContentTypes:ContentTypes(mode, options)
                                asCopy:NO];
        picker.allowsMultipleSelection         = mode == Mode::FILES;
        picker.shouldShowFileExtensions        = YES;
        if (!options.title_.empty()) {
            picker.title = [NSString stringWithUTF8String:options.title_.c_str()];
        }
        if (!options.initial_directory_.empty()) {
            picker.directoryURL =
                [NSURL fileURLWithFileSystemRepresentation:options.initial_directory_.c_str()
                                               isDirectory:YES
                                             relativeToURL:nil];
        }

        /*
         * UIKit's delegate properties are weak. Retain the receiver until picker destruction.
         */
        static char           kDelegateKey;
        NXRDocumentSelection* delegate = [NXRDocumentSelection new];
        delegate->complete_            = std::move(complete);
        objc_setAssociatedObject(
            picker, &kDelegateKey, delegate, OBJC_ASSOCIATION_RETAIN_NONATOMIC);
        picker.delegate                        = delegate;
        picker.presentationController.delegate = delegate;
        [presenter presentViewController:picker animated:YES completion:nil];
    } else {
        complete(Fail(std::errc::operation_not_supported));
    }
}

}
