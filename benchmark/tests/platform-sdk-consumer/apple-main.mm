/**
 * @file apple-main.mm
 * @brief Runs the installed SDK checks in an iOS, iPadOS, tvOS or visionOS application.
 */

#import <UIKit/UIKit.h>

/**
 * @brief Runs the same installed SDK checks as the command-line host.
 * @return Zero when all backend lifetimes complete successfully.
 */
int RunPlatformSdkConsumer();

/**
 * @brief Owns the test window and starts the checks once per process.
 */
@interface NXRPlatformSdkTestDelegate : UIResponder <UIApplicationDelegate, UIWindowSceneDelegate> {
    /**
     * @brief Holds the test window while the scene is connected.
     */
    UIWindow* window_;
}
@end

@implementation NXRPlatformSdkTestDelegate

/**
 * @brief Shows the result and leaves the application's main queue available to the backend.
 * @param scene Scene connecting to the application.
 * @param session Session that owns the scene.
 * @param options System-provided scene connection inputs.
 */
- (void)scene:(UIScene*)scene
    willConnectToSession:(UISceneSession*)session
                 options:(UISceneConnectionOptions*)options {
    (void)session;
    (void)options;
    if (![scene isKindOfClass:UIWindowScene.class]) {
        return;
    }

    // The main queue owns the visible result, including when a scene reconnects.
    static __weak UILabel* currentLabel;
    static NSString*       summary = @"Running platform SDK checks…";
    UILabel*               status  = [[UILabel alloc] init];
    status.text                    = summary;
    status.textAlignment           = NSTextAlignmentCenter;
    status.numberOfLines           = 0;
    currentLabel                   = status;

    UIViewController* controller = [[UIViewController alloc] init];
    controller.view              = status;
    window_                      = [[UIWindow alloc] initWithWindowScene:(UIWindowScene*)scene];
    window_.rootViewController   = controller;
    [window_ makeKeyAndVisible];

    // Write an atomic result in the sandbox for simulator automation and device diagnostics.
    static dispatch_once_t started;
    dispatch_once(&started, ^{
      NSString* path =
          [NSTemporaryDirectory() stringByAppendingPathComponent:@"nxr-platform-sdk-result.txt"];
      [NSFileManager.defaultManager removeItemAtPath:path error:nullptr];
      dispatch_async(dispatch_get_global_queue(QOS_CLASS_USER_INITIATED, 0), ^{
        @autoreleasepool {
            const bool passed = RunPlatformSdkConsumer() == 0;
            NSString*  result = passed ? @"PASS\n" : @"FAIL\n";
            NSError*   error  = nil;
            const bool saved  = [result writeToFile:path
                                        atomically:YES
                                          encoding:NSUTF8StringEncoding
                                             error:&error];
            if (!saved) {
                NSLog(@"Could not write SDK test result: %@", error);
            }
            dispatch_async(dispatch_get_main_queue(), ^{
              summary =
                  saved && passed ? @"Platform SDK checks passed" : @"Platform SDK checks failed";
              currentLabel.text = summary;
            });
        }
      });
    });
}

@end

/**
 * @brief Enters UIKit before the installed SDK is used.
 * @param argc Number of command-line arguments.
 * @param argv Null-terminated command-line arguments.
 * @return UIKit process status if the application lifecycle returns.
 */
int main(int argc, char** argv) {
    @autoreleasepool {
        return UIApplicationMain(
            argc, argv, nil, NSStringFromClass(NXRPlatformSdkTestDelegate.class));
    }
}
