/**
 * @file platform_apple_notifications.mm
 * @brief Supplies native macOS helpers for platform acceptance tests.
 */

#import <Foundation/Foundation.h>

/**
 * @brief Posts an in-process notification without changing the wall clock.
 */
void PostTestClockChange() {
    @autoreleasepool {
        // Emit the notification in this process without changing the system clock.
        [NSNotificationCenter.defaultCenter postNotificationName:NSSystemClockDidChangeNotification
                                                          object:nil];
    }
}

/**
 * @brief Restricts the login item test to a disposable application bundle.
 * @return True when the test process has the dedicated bundle identifier prefix.
 */
bool IsLoginStartupTestBundle() {
    @autoreleasepool {
        return [NSBundle.mainBundle.bundleIdentifier hasPrefix:@"org.nxr.platform-startup-test."] &&
               [NSBundle.mainBundle.bundleURL.pathExtension isEqualToString:@"app"];
    }
}
