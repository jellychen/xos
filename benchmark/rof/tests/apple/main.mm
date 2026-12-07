/**
 * @file main.mm
 * @brief Executes the ROF suite with the filesystem sandbox of a UIKit application.
 */

#include "../run-tests.h"

#include <cstdio>
#include <cstdlib>

#import <UIKit/UIKit.h>

/**
 * @brief Connects the first scene and starts the ROF test command.
 */
@interface ROFTestDelegate : UIResponder <UIApplicationDelegate, UIWindowSceneDelegate> {
    /**
     * @brief Retains the scene window until the test process exits.
     */
    UIWindow* window_;
}
@end

@implementation ROFTestDelegate

/**
 * @brief Select the test delegate for the application's scene.
 * @param application Application starting a scene.
 * @param session Session that supplies the platform's scene role.
 * @param options UIKit connection inputs.
 * @return Configuration using the shared scene delegate.
 */
- (UISceneConfiguration*)application:(UIApplication*)application
    configurationForConnectingSceneSession:(UISceneSession*)session
                                   options:(UISceneConnectionOptions*)options {
    static_cast<void>(application);
    static_cast<void>(options);
    auto* configuration = [[UISceneConfiguration alloc] initWithName:nil sessionRole:session.role];
    configuration.delegateClass = ROFTestDelegate.class;
    return configuration;
}

/**
 * @brief Launch the suite on a worker once the application filesystem is available.
 * @param scene Scene receiving the test window.
 * @param session UIKit scene session.
 * @param options UIKit connection inputs.
 */
- (void)scene:(UIScene*)scene
    willConnectToSession:(UISceneSession*)session
                 options:(UISceneConnectionOptions*)options {
    static_cast<void>(session);
    static_cast<void>(options);

    // Use an ordinary application scene so the suite exercises its true sandbox directories.
    window_                    = [[UIWindow alloc] initWithWindowScene:(UIWindowScene*)scene];
    window_.rootViewController = [[UIViewController alloc] init];
    [window_ makeKeyAndVisible];

    static dispatch_once_t once;
    dispatch_once(&once, ^{
      dispatch_async(dispatch_get_global_queue(QOS_CLASS_USER_INITIATED, 0), ^{
        @autoreleasepool {
            const int status = XOS::Rof::Tests::RunRofTests();
            std::puts(status == 0 ? "ROF_TESTS_PASSED" : "ROF_TESTS_FAILED");
            std::fflush(stdout);
            std::exit(status);
        }
      });
    });
}

@end

/**
 * @brief Enter the UIKit lifecycle before running the ROF tests.
 * @param argc Command-line argument count.
 * @param argv Null-terminated arguments.
 * @return Exit status provided by UIKit.
 */
int main(int argc, char** argv) {
    @autoreleasepool {
        return UIApplicationMain(argc, argv, nil, NSStringFromClass(ROFTestDelegate.class));
    }
}
