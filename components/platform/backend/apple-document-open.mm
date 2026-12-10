/**
 * @file apple-document-open.mm
 * @brief Presents the native Open In menu for files on UIKit targets.
 */

#include "file-open-native.h"

#include "backend-internal.h"

#import <UIKit/UIKit.h>

/**
 * @brief Keeps the document interaction controller alive until its menu closes.
 */
@interface NXRDocumentOpenSession : NSObject <UIDocumentInteractionControllerDelegate>
/**
 * @brief Current menu, retained throughout UIKit's application-selection interaction.
 */
@property(nonatomic, strong) UIDocumentInteractionController* picker;
@end

@implementation NXRDocumentOpenSession

/**
 * @brief Releases the interaction when UIKit dismisses its application menu.
 * @param controller Controller whose menu has closed.
 */
- (void)documentInteractionControllerDidDismissOpenInMenu:
    (UIDocumentInteractionController*)controller {
    if (self.picker == controller) {
        self.picker = nil;
    }
}

@end

namespace XOS::Platform::Internal {
namespace {

/**
 * @brief Identifies the active key window to anchor UIKit's document menu.
 * @return The unique visible key window, or nil outside a usable UIKit scene.
 */
UIWindow* ActiveWindow() {
    if (!NSThread.isMainThread) {
        return nil;
    }
    UIWindow* active = nil;
    for (UIScene* scene in UIApplication.sharedApplication.connectedScenes) {
        if (scene.activationState != UISceneActivationStateForegroundActive ||
            ![scene isKindOfClass:UIWindowScene.class]) {
            continue;
        }
        for (UIWindow* window in ((UIWindowScene*)scene).windows) {
            if (window.isKeyWindow && !window.isHidden && window.rootViewController) {
                // A request with no scene parameter must not choose between two active windows.
                if (active) {
                    return nil;
                }
                active = window;
            }
        }
    }
    return active;
}

}  // namespace

/**
 * @brief Checks UIKit's document chooser and foreground scene requirements.
 * @param mode Explicit application or system chooser mode.
 * @return Chooser availability, or unsupported for explicit application selection.
 */
Availability QueryNativeFileOpen(FileOpenMode mode) {
    if (mode != FileOpenMode::CHOOSE_APPLICATION) {
        return Availability::UNSUPPORTED;
    }
    @autoreleasepool {
        return ActiveWindow() ? Availability::AVAILABLE : Availability::UNAVAILABLE;
    }
}

/**
 * @brief Lets the user open the file in a compatible registered UIKit application.
 * @param path Validated absolute path to a regular file accessible to the host app.
 * @param options Handler selection strategy.
 * @return Accepted menu presentation or a portable error.
 */
ActionResult OpenNativeFile(const std::filesystem::path& path, const FileOpenOptions& options) {
    if (options.mode_ != FileOpenMode::CHOOSE_APPLICATION) {
        return Unsupported();
    }
    @autoreleasepool {
        UIWindow* window = ActiveWindow();
        if (!window) {
            return Unavailable(
                "Opening a document menu requires an active UIKit scene and main thread");
        }
        static NXRDocumentOpenSession* session = [[NXRDocumentOpenSession alloc] init];
        if (session.picker) {
            return Error{ErrorCode::CONFLICT, "An application picker is already active"};
        }
        NSURL* source = [NSURL fileURLWithFileSystemRepresentation:path.c_str()
                                                       isDirectory:NO
                                                     relativeToURL:nil];
        UIDocumentInteractionController* picker =
            [UIDocumentInteractionController interactionControllerWithURL:source];
        picker.delegate   = session;
        session.picker    = picker;
        const auto bounds = window.bounds;
        const auto anchor = CGRectMake(CGRectGetMidX(bounds), CGRectGetMidY(bounds), 1, 1);
        if (![picker presentOpenInMenuFromRect:anchor inView:window animated:YES]) {
            session.picker = nil;
            return Unavailable("No installed application can open this document");
        }
        return std::monostate{};
    }
}

}  // namespace XOS::Platform::Internal
