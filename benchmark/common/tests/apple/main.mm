/**
 * @file main.mm
 * @brief Runs Common regressions within a UIKit application container.
 */

#include "../../../../common/diagnostics/check.h"
#include "../../../../common/thread/event-looper.h"
#include "../../../../common/thread/waitable-event.h"
#include "../../../../common/timer/timer.h"
#include "../run-tests.h"

#include <chrono>
#include <cstdio>
#include <memory>
#include <string>
#include <utility>

#import <UIKit/UIKit.h>

/**
 * @brief Hosts the test status window and runs the suite once per application launch.
 */
@interface NXRCommonTestDelegate : UIResponder <UIApplicationDelegate, UIWindowSceneDelegate> {
    /**
     * @brief Scene window retained until disconnect or application termination.
     */
    UIWindow* window_;

    /**
     * @brief Timer and task source attached to the UIKit main run loop for the suite.
     */
    std::unique_ptr<XOS::Common::EventLooper> host_looper_;
}
@end

@implementation NXRCommonTestDelegate

/**
 * @brief Configure the scene to use the same test host on each UIKit platform.
 * @param application Application connecting the scene.
 * @param connectingSceneSession Session whose role determines the scene type.
 * @param options System inputs for the scene connection.
 * @return Configuration that installs the common scene delegate.
 */
- (UISceneConfiguration*)application:(UIApplication*)application
    configurationForConnectingSceneSession:(UISceneSession*)connectingSceneSession
                                   options:(UISceneConnectionOptions*)options {
    static_cast<void>(application);
    static_cast<void>(options);
    UISceneConfiguration* configuration =
        [[UISceneConfiguration alloc] initWithName:nil sessionRole:connectingSceneSession.role];
    configuration.delegateClass = NXRCommonTestDelegate.class;
    return configuration;
}

/**
 * @brief Show test progress and give the suite its own thread for native loop and blocking tests.
 * @param scene Scene being attached to the application.
 * @param session Session that owns the scene.
 * @param connectionOptions System inputs for the scene connection.
 */
- (void)scene:(UIScene*)scene
    willConnectToSession:(UISceneSession*)session
                 options:(UISceneConnectionOptions*)connectionOptions {
    static_cast<void>(session);
    static_cast<void>(connectionOptions);
    CHECK([scene isKindOfClass:UIWindowScene.class]);

    // Track the current scene on the main queue so reconnecting shows the latest result.
    static __weak UILabel* activeStatus;
    static bool            started;
    static bool            passed;
    UILabel*               status = [[UILabel alloc] init];
    status.textAlignment          = NSTextAlignmentCenter;
    status.numberOfLines          = 0;
    status.text                   = passed ? @"All Common tests passed" : @"Running Common tests…";
    activeStatus                  = status;
    if (!started) {
        started = true;
        using namespace XOS::Common;
        using namespace std::chrono_literals;
        auto created = EventLooper::Create(EventLooper::Mode::HOST);
        CHECK(created);
        host_looper_      = std::move(created).GetValue();
        const auto runner = EventLooper::CurrentTaskRunner();
        dispatch_async(dispatch_get_global_queue(QOS_CLASS_USER_INITIATED, 0), ^{
          @autoreleasepool {
              const auto delivered =
                  std::make_shared<WaitableEvent>(WaitableEvent::ResetMode::MANUAL);
              CHECK(runner.TryPost(SequencedTaskRunner::Task([delivered] {
                  CHECK([NSThread isMainThread] && Timer::Current());
                  CHECK(Timer::Current()->SetTimeout(
                      [delivered] {
                          CHECK([NSThread isMainThread]);
                          delivered->Signal();
                      },
                      10));
              })));
              CHECK(delivered->WaitUntil(Deadline::After(8s)));
              std::fputs("COMMON_UIKIT_HOST_PASSED\n", stdout);
              std::fflush(stdout);
              const char* path = NSBundle.mainBundle.executablePath.fileSystemRepresentation;
              CHECK(path != nullptr);
              std::string executable(path);
              XOS::Common::Tests::RunCommonTests(executable.data());
              std::fputs("COMMON_TESTS_PASSED\n", stdout);
              std::fflush(stdout);
              dispatch_async(dispatch_get_main_queue(), ^{
                passed            = true;
                activeStatus.text = @"All Common tests passed";
              });
          }
        });
    }

    UIViewController* controller = [[UIViewController alloc] init];
    controller.view              = status;
    window_                      = [[UIWindow alloc] initWithWindowScene:(UIWindowScene*)scene];
    window_.rootViewController   = controller;
    [window_ makeKeyAndVisible];
}

@end

/**
 * @brief Enter the system application lifecycle before running the suite.
 * @param argc Number of command-line arguments.
 * @param argv Null-terminated argument strings.
 * @return UIKit application status if the system lifecycle returns.
 */
int main(int argc, char** argv) {
    @autoreleasepool {
        return UIApplicationMain(argc, argv, nil, NSStringFromClass(NXRCommonTestDelegate.class));
    }
}
