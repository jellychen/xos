/**
 * @file tray-item.mm
 * @brief Publishes native macOS menu bar items and relays their actions.
 */

#include "../../desktop-internal.h"

#import <AppKit/AppKit.h>

using XOS::Platform::TrayCallback;
using XOS::Platform::TrayEventKind;

/**
 * @brief Keeps actions scoped to the system's button and menu items.
 */
@interface NXRPlatformTrayTarget : NSObject {
@public
    TrayCallback signal_;
    NSMenu*      menu_;
}

/**
 * @brief Sends a left click to the worker and opens the system menu on a right click.
 * @param sender Menu bar button owned by the system status item.
 */
- (void)Activate:(NSStatusBarButton*)sender;

/**
 * @brief Sends the application identifier associated with the selected action.
 * @param sender Native menu item carrying the application identifier in its tag.
 */
- (void)Select:(NSMenuItem*)sender;
@end

@implementation NXRPlatformTrayTarget

/**
 * @brief Sends a left click to the worker and opens the system menu on a right click.
 * @param sender Menu bar button owned by the system status item.
 */
- (void)Activate:(NSStatusBarButton*)sender {
    NSEvent* event = NSApp.currentEvent;
    if (event.type == NSEventTypeRightMouseUp && menu_.numberOfItems) {
        [menu_ popUpMenuPositioningItem:nil atLocation:NSMakePoint(0, 0) inView:sender];
        return;
    }
    signal_({TrayEventKind::ACTIVATED, std::nullopt});
}

/**
 * @brief Sends the application identifier associated with the selected action.
 * @param sender Native menu item carrying the application identifier in its tag.
 */
- (void)Select:(NSMenuItem*)sender {
    signal_({TrayEventKind::MENU_ACTION, static_cast<std::uint32_t>(sender.tag)});
}

@end

namespace XOS::Platform::Internal {
namespace {

/**
 * @brief Owns a status item and keeps its AppKit action target alive.
 */
struct MacTrayRegistration {
    // AppKit owns the status item while inserted and borrows the target for actions.
    NSStatusItem*          item_;
    NXRPlatformTrayTarget* target_;

    /**
     * @brief Removes the item from the menu bar on the AppKit thread.
     */
    ~MacTrayRegistration() {
        if (NSThread.isMainThread) {
            if (item_) {
                [NSStatusBar.systemStatusBar removeStatusItem:item_];
            }
        } else {
            NSStatusItem*          item   = item_;
            NXRPlatformTrayTarget* target = target_;
            dispatch_async(dispatch_get_main_queue(), ^{
              (void)target;
              if (item) {
                  [NSStatusBar.systemStatusBar removeStatusItem:item];
              }
            });
        }
    }
};

}  // namespace

/**
 * @brief Reports AppKit status-item support for the macOS adapter.
 * @return Available. Publication still requires the AppKit main thread.
 */
Availability QueryNativeTray() {
    return Availability::AVAILABLE;
}

/**
 * @brief Publishes a status item and its optional menu on the AppKit main thread.
 * @param options Tooltip, optional local image and menu actions to publish.
 * @param signal Receives activation and action events forwarded by the AppKit target.
 * @return An owning registration or an error when the item cannot be created.
 */
Result<std::shared_ptr<void>> AddNativeTrayItem(
    const TrayItemOptions& options,
    TrayCallback           signal) {
    if (!NSThread.isMainThread) {
        return Error{ErrorCode::INVALID_ARGUMENT, "Add a macOS menu bar item on the main thread"};
    }
    @autoreleasepool {
        NSImage* icon = [NSImage imageNamed:NSImageNameApplicationIcon];
        if (!options.icon_.empty()) {
            const auto& path = options.icon_.native();
            NSString*   local =
                [NSFileManager.defaultManager stringWithFileSystemRepresentation:path.c_str()
                                                                          length:path.size()];
            icon = [[NSImage alloc] initWithContentsOfFile:local];
            if (!icon) {
                return Error{ErrorCode::UNAVAILABLE, "Unable to load the macOS menu bar icon"};
            }
        }
        NSString* tooltip = [NSString stringWithUTF8String:options.tooltip_.c_str()];
        if (!tooltip) {
            return Error{ErrorCode::INVALID_ARGUMENT, "Tray tooltip must be valid UTF-8"};
        }
        auto watch                             = std::make_shared<MacTrayRegistration>();
        watch->target_                         = [NXRPlatformTrayTarget new];
        watch->target_->signal_                = std::move(signal);
        watch->target_->menu_                  = [NSMenu new];
        watch->target_->menu_.autoenablesItems = NO;
        for (const auto& action : options.menu_) {
            NSString* label = [NSString stringWithUTF8String:action.label_.c_str()];
            if (!label) {
                return Error{ErrorCode::INVALID_ARGUMENT, "Tray labels must be valid UTF-8"};
            }
            NSMenuItem* item = [[NSMenuItem alloc] initWithTitle:label
                                                          action:@selector(Select:)
                                                   keyEquivalent:@""];
            item.enabled     = action.enabled_;
            item.target      = watch->target_;
            item.tag         = action.id_;
            [watch->target_->menu_ addItem:item];
        }

        watch->item_ = [NSStatusBar.systemStatusBar statusItemWithLength:NSSquareStatusItemLength];
        NSStatusBarButton* button = watch->item_.button;
        if (!button) {
            return Error{ErrorCode::UNAVAILABLE, "The macOS status bar could not create an item"};
        }
        button.image        = icon;
        button.imageScaling = NSImageScaleProportionallyDown;
        button.toolTip      = tooltip;
        button.target       = watch->target_;
        button.action       = @selector(Activate:);
        [button sendActionOn:NSEventMaskLeftMouseUp | NSEventMaskRightMouseUp];
        return std::shared_ptr<void>(std::move(watch));
    }
}

}  // namespace XOS::Platform::Internal
