/**
 * @file appkit-notification.mm
 * @brief Deliver desktop notifications through the macOS user notification service.
 */

#if !defined(XOS_UI_DISABLE_VIEW_NOTIFICATION)

#import <AppKit/AppKit.h>
#import <UserNotifications/UserNotifications.h>

#include "../../../view/x/notification.h"

namespace XOS::UI::Detail {

/**
 * @brief Submit a native notification and report whether delivery was accepted.
 * @param options Configuration for this request.
 * @param complete Completion callback for the operation.
 */
void PostDesktopNotification(
    const ToastOptions& options,
    std::string,
    std::function<void(bool)> complete) {
    /*
     * A foreground app normally gets no visible banner. Leave its delegate and
     * authorization policy untouched. Command-line tools have no notification identity.
     */
    if (NSApp.isActive || !NSBundle.mainBundle.bundleIdentifier.length) {
        return complete(false);
    }
    if (@available(macOS 10.14, *)) {
        auto* title = [NSString stringWithUTF8String:options.title_.c_str()];
        auto* body  = [NSString stringWithUTF8String:options.message_.c_str()];
        if (!title || !body) {
            return complete(false);
        }
        auto* center = UNUserNotificationCenter.currentNotificationCenter;
        auto  finish = ^(bool posted) {
          dispatch_async(dispatch_get_main_queue(), ^{
            complete(posted);
          });
        };
        [center getNotificationSettingsWithCompletionHandler:^(UNNotificationSettings* settings) {
          if (settings.authorizationStatus != UNAuthorizationStatusAuthorized ||
              settings.alertSetting != UNNotificationSettingEnabled) {
              finish(false);
              return;
          }
          auto* content = [UNMutableNotificationContent new];
          content.title = title;
          content.body  = body;
          auto* request = [UNNotificationRequest requestWithIdentifier:NSUUID.UUID.UUIDString
                                                               content:content
                                                               trigger:nil];
          [center addNotificationRequest:request
                   withCompletionHandler:^(NSError* error) {
                     finish(error == nil);
                   }];
        }];
    } else {
        complete(false);
    }
}

}

#endif
