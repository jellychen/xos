/**
 * @file backend.mm
 * @brief Drive one frame from an Apple display link.
 */

#include "../backend.h"
#include "../../system-support.h"

#import <UIKit/UIKit.h>
#import <QuartzCore/QuartzCore.h>

/**
 * @brief ARC target retained by the display link until its first tick.
 */
@interface NXRFrameTarget : NSObject
/**
 * @brief Opaque batch identifier.
 */
@property(nonatomic) uintptr_t ticket_;
/**
 * @brief Consume the single display-link notification before entering application code.
 * @param link Run-loop retained source. Invalidation releases its target.
 */
- (void)Tick:(CADisplayLink*)link;
@end

@implementation NXRFrameTarget

/**
 * @brief Consume the single display-link notification before entering application code.
 * @param link Run-loop retained source. Invalidation releases its target.
 */
- (void)Tick:(CADisplayLink*)link {
    /*
     * Capture both values before invalidation releases the run loop's target.
     */
    const auto   ticket = self.ticket_;
    const double time   = link.timestamp * 1000.0;
    [link invalidate];
    XOS::Animation::Detail::Deliver(ticket, time);
}

@end

namespace XOS::Animation {

namespace {

/**
 * @brief Borrow a window without transferring native ownership.
 * @param window Explicit handle or null for the current application window.
 * @return Selected window or nil.
 */
UIWindow* Resolve(void* window) {
    if (window) {
        return (__bridge UIWindow*)window;
    }
    /*
     * Multiple independent scenes can own windows. Prefer the foreground key window.
     */
    for (UIScene* scene in UIApplication.sharedApplication.connectedScenes) {
        if (scene.activationState == UISceneActivationStateForegroundActive &&
            [scene isKindOfClass:UIWindowScene.class]) {
            for (UIWindow* candidate in ((UIWindowScene*)scene).windows) {
                if (candidate.isKeyWindow) {
                    return candidate;
                }
            }
        }
    }
    return nil;
}

/**
 * @brief Copy logical geometry and pixel scale.
 * @param screen Live display object.
 * @return Snapshot for the current configuration.
 */
Display Describe(UIScreen* screen) {
    /*
     * Native coordinates are points. Keep the origin for desktop placement.
     */
    const auto bounds = screen.bounds;
    return {
        reinterpret_cast<DisplayId>((__bridge void*)screen),
        static_cast<int>(bounds.origin.x),
        static_cast<int>(bounds.origin.y),
        static_cast<int>(bounds.size.width),
        static_cast<int>(bounds.size.height),
        screen.scale,
        static_cast<double>(screen.maximumFramesPerSecond),
        screen == UIScreen.mainScreen};
}

}

/**
 * @brief Find the application window on the UI thread.
 * @param window Receives a borrowed handle valid until native destruction on success.
 * @return OK, NOT_FOUND when no window exists, or UNSUPPORTED.
 */
[[nodiscard]] DisplayStatus GetDefaultWindow(void*& window) {
    /*
     * Native window lookup and run-loop delivery must use the same main thread.
     */
    if (!NSThread.isMainThread) {
        return DisplayStatus::FAILED;
    }

    window = (__bridge void*)Resolve(nullptr);
    return window ? DisplayStatus::OK : DisplayStatus::NOT_FOUND;
}

/**
 * @brief Snapshot connected displays on the UI thread.
 * @param displays Receives the owned snapshot on success.
 * @return OK, NOT_FOUND for no outputs, or a platform error.
 */
[[nodiscard]] DisplayStatus EnumerateDisplays(std::vector<Display>& displays) {
    /*
     * Native window lookup and run-loop delivery must use the same main thread.
     */
    if (!NSThread.isMainThread) {
        return DisplayStatus::FAILED;
    }

    displays.clear();
    for (UIScreen* screen in UIScreen.screens) {
        displays.push_back(Describe(screen));
    }
    return displays.empty() ? DisplayStatus::NOT_FOUND : DisplayStatus::OK;
}

/**
 * @brief Resolve the output containing the window on the UI thread.
 * @param display Receives current output properties on success.
 * @param window Borrowed native window or null to query the primary display.
 * @return OK, NOT_FOUND for missing resources, or a platform error.
 */
[[nodiscard]] DisplayStatus GetWindowDisplay(Display& display, void* window) {
    /*
     * Native window lookup and run-loop delivery must use the same main thread.
     */
    if (!NSThread.isMainThread) {
        return DisplayStatus::FAILED;
    }

    UIScreen* screen = window ? Resolve(window).screen : UIScreen.mainScreen;
    if (!screen) {
        return DisplayStatus::NOT_FOUND;
    }
    display = Describe(screen);
    return DisplayStatus::OK;
}

/**
 * @brief Ask the desktop to center a normal window on an output on the UI thread.
 * @param id Current display identifier from EnumerateDisplays.
 * @param window Borrowed native window to move or null for the active application window.
 * @return OK when submitted, NOT_FOUND for missing resources, or a platform error.
 */
[[nodiscard]] DisplayStatus MoveWindowToDisplay(DisplayId id, void* window) {
    /*
     * Native window lookup and run-loop delivery must use the same main thread.
     */
    if (!NSThread.isMainThread) {
        return DisplayStatus::FAILED;
    }

    (void)id;
    (void)window;
    return DisplayStatus::UNSUPPORTED;
}

/**
 * @brief Report native frame and display capabilities without scheduling work.
 * @return Full, partial or unavailable support in the current build and system.
 */
[[nodiscard]] XOS::SystemSupport IsCurrentSystemSupported() noexcept {
    return SystemSupport::PARTIALLY_SUPPORTED;
}

namespace Detail {

/**
 * @brief Arm one native frame notification on the calling UI thread.
 * @param ticket Unique batch identifier to pass to Deliver asynchronously.
 * @param window Borrowed native window or null for the primary display clock.
 * @return OK when armed or a platform error.
 */
[[nodiscard]] DisplayStatus Schedule(RequestId ticket, void* window) {
    /*
     * Native window lookup and run-loop delivery must use the same main thread.
     */
    if (!NSThread.isMainThread) {
        return DisplayStatus::FAILED;
    }

    /*
     * The run loop owns the link and the link retains its target through the first tick.
     */
    NXRFrameTarget* target = [NXRFrameTarget new];
    target.ticket_         = ticket;

    UIScreen*      screen = window ? Resolve(window).screen : UIScreen.mainScreen;
    CADisplayLink* link   = [screen displayLinkWithTarget:target selector:@selector(Tick:)];
    if (!link) {
        return DisplayStatus::FAILED;
    }
    SetCancellation(ticket, [link] { [link invalidate]; });
    [link addToRunLoop:NSRunLoop.mainRunLoop forMode:NSRunLoopCommonModes];
    return DisplayStatus::OK;
}

}

}
