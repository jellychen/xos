/**
 * @file fskit.mm
 * @brief Detect the enabled FSKit app extension before starting macFUSE.
 */

#include "fskit.h"

#import <Foundation/Foundation.h>

#if __has_include(<FSKit/FSKit.h>)
#import <FSKit/FSKit.h>
#endif

namespace XOS::Strata::Platform {

/**
 * @brief Query enabled macFUSE FSKit modules without requiring FSKit on older hosts.
 * @return True for an installed and enabled bridge on a compatible system.
 */
bool FsKitEnabled() noexcept {
#if __has_include(<FSKit/FSKit.h>)
    if (@available(macOS 15.4, *)) {
        @autoreleasepool {
            /*
             * Do not link the framework strongly on older deployments. The system
             * bundle remains loaded for any asynchronous callbacks after timeout.
             */
            NSBundle* framework =
                [NSBundle bundleWithPath:@"/System/Library/Frameworks/FSKit.framework"];
            if (![framework load]) {
                return false;
            }
            Class     type   = NSClassFromString(@"FSClient");
            FSClient* client = [type sharedInstance];
            if (!client) {
                return false;
            }

            /*
             * ARC retains the semaphore and flag for the completion block even
             * if the caller switches to the local transport before discovery finishes.
             */
            dispatch_semaphore_t done      = dispatch_semaphore_create(0);
            __block BOOL         available = NO;
            [client fetchInstalledExtensionsWithCompletionHandler:^(
                        NSArray<FSModuleIdentity*>* modules, NSError* error) {
              if (!error) {
                  for (FSModuleIdentity* item in modules) {
                      if (item.isEnabled && [item.bundleIdentifier hasPrefix:@"io.macfuse."]) {
                          available = YES;
                          break;
                      }
                  }
              }
              dispatch_semaphore_signal(done);
            }];
            return dispatch_semaphore_wait(done, dispatch_time(DISPATCH_TIME_NOW, NSEC_PER_SEC)) ==
                       0 &&
                   available;
        }
    }
#endif
    return false;
}

}
