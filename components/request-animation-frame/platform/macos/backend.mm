/**
 * @file backend.mm
 * @brief Drive one frame from an Apple display link.
 */

#include "../backend.h"
#include "../../system-support.h"

#import <AppKit/AppKit.h>
#import <CoreVideo/CoreVideo.h>
#import <QuartzCore/QuartzCore.h>

/**
 * @brief ARC target retained by the display link until its first tick.
 */
API_AVAILABLE(macos(14.0))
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
NSWindow* Resolve(void* window) {
    if (window) {
        return (__bridge NSWindow*)window;
    }
    return NSApp.keyWindow ?: NSApp.mainWindow;
}

/**
 * @brief Copy logical geometry and pixel scale.
 * @param screen Live display object.
 * @return Snapshot for the current configuration.
 */
Display Describe(NSScreen* screen) {
    /*
     * Native coordinates are points. Keep the origin for desktop placement.
     */
    const auto bounds    = screen.frame;
    double     frequency = 0;
    if (@available(macOS 12, *)) {
        frequency = screen.maximumFramesPerSecond;
    }
    return {
        [screen.deviceDescription[@"NSScreenNumber"] unsignedIntValue],
        static_cast<int>(bounds.origin.x),
        static_cast<int>(bounds.origin.y),
        static_cast<int>(bounds.size.width),
        static_cast<int>(bounds.size.height),
        screen.backingScaleFactor,
        frequency,
        screen == NSScreen.screens.firstObject};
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
    for (NSScreen* screen in NSScreen.screens) {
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

    NSScreen* screen = window ? Resolve(window).screen : NSScreen.screens.firstObject;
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

    NSWindow* target = Resolve(window);
    if (!target) {
        return DisplayStatus::NOT_FOUND;
    }

    /*
     * Center in usable space, excluding the menu bar and Dock.
     */
    for (NSScreen* screen in NSScreen.screens) {
        if (Describe(screen).id_ == id) {
            const auto area = screen.visibleFrame;
            const auto size = target.frame.size;
            [target
                setFrameOrigin:NSMakePoint(
                                   NSMidX(area) - size.width / 2, NSMidY(area) - size.height / 2)];
            return DisplayStatus::OK;
        }
    }
    return DisplayStatus::NOT_FOUND;
}

/**
 * @brief Report native frame and display capabilities without scheduling work.
 * @return Full, partial or unavailable support in the current build and system.
 */
[[nodiscard]] XOS::SystemSupport IsCurrentSystemSupported() noexcept {
    return SystemSupport::SUPPORTED;
}

namespace Detail {

#if __MAC_OS_X_VERSION_MIN_REQUIRED < 140000
namespace {

/**
 * @brief Arm a Core Video display clock on older macOS releases.
 * @param ticket Opaque identifier for the main-thread batch.
 * @param screen Output selected when the request was submitted.
 * @return OK when the source is running, otherwise a native scheduling error.
 */
DisplayStatus ScheduleLegacy(RequestId ticket, NSScreen* screen)
    API_DEPRECATED("Use NSScreen display links", macos(10.8, 14.0)) {
    /*
     * The first callback transfers the create reference to the main queue. Further
     * notifications before the main thread stops the link must not release it again.
     */
    CVDisplayLinkRef link = nullptr;
    if (!screen ||
        CVDisplayLinkCreateWithCGDisplay(
            static_cast<CGDirectDisplayID>(Describe(screen).id_), &link) != kCVReturnSuccess) {
        return DisplayStatus::FAILED;
    }
    __block bool sent   = false;
    const auto   result = CVDisplayLinkSetOutputHandler(
        link,
        ^CVReturn(
            CVDisplayLinkRef   source,
            const CVTimeStamp* now,
            const CVTimeStamp*,
            CVOptionFlags,
            CVOptionFlags*) {
          if (!sent) {
              sent              = true;
              const double time = now->hostTime * 1000.0 / CVGetHostClockFrequency();
              dispatch_async(dispatch_get_main_queue(), ^{
                CVDisplayLinkStop(source);
                CVDisplayLinkRelease(source);
                Deliver(ticket, time);
              });
          }
          return kCVReturnSuccess;
        });
    if (result != kCVReturnSuccess || CVDisplayLinkStart(link) != kCVReturnSuccess) {
        CVDisplayLinkRelease(link);
        return DisplayStatus::FAILED;
    }
    return DisplayStatus::OK;
}

}
#endif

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
    if (@available(macOS 14, *)) {
        NXRFrameTarget* target = [NXRFrameTarget new];
        target.ticket_         = ticket;
        NSScreen*      screen  = window ? Resolve(window).screen : NSScreen.screens.firstObject;
        CADisplayLink* link    = [screen displayLinkWithTarget:target selector:@selector(Tick:)];
        if (!link) {
            return DisplayStatus::FAILED;
        }
        SetCancellation(ticket, [link] { [link invalidate]; });
        [link addToRunLoop:NSRunLoop.mainRunLoop forMode:NSRunLoopCommonModes];
        return DisplayStatus::OK;
    }
#if __MAC_OS_X_VERSION_MIN_REQUIRED < 140000
    return ScheduleLegacy(ticket, window ? Resolve(window).screen : NSScreen.screens.firstObject);
#else
    return DisplayStatus::UNSUPPORTED;
#endif
}

}

}
