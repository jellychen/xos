/**
 * @file macos.mm
 * @brief Verify AppKit output selection and real display-link delivery.
 */

#include "../../components/request-animation-frame/animation.h"
#include "../../components/request-animation-frame/screens.h"

#include <thread>

#import <AppKit/AppKit.h>

/**
 * @brief Exercise an offscreen test window without modifying user windows.
 * @return Zero after successful delivery or on a system without a display link.
 */
int main() {
    using namespace XOS::Animation;
    @autoreleasepool {
        [NSApplication sharedApplication];

        /*
         * An accidental background registration must never strand a pending callback.
         */
        FrameState  state = FrameState::INVALID;
        std::thread worker(
            [&] { state = GetAnimationFrameStatus(RequestAnimationFrame([](double) {})); });
        worker.join();
        if (state != FrameState::FAILED) {
            return 4;
        }
        if (IsCurrentSystemSupported() == XOS::SystemSupport::UNSUPPORTED) {
            return 0;
        }

        /*
         * Move only a temporary window and verify the reported output.
         */
        std::vector<Display> displays;
        if (EnumerateDisplays(displays) != DisplayStatus::OK) {
            return 1;
        }
        /*
         * The primary display is available even without a focused application window.
         */
        Display primary;
        if (GetPrimaryDisplay(primary) != DisplayStatus::OK || !primary.primary_ ||
            primary.width_ <= 0 || primary.height_ <= 0) {
            return 5;
        }
        auto      defaultFrame = RequestAnimationFrame([](double) {});
        NSWindow* window       = [[NSWindow alloc] initWithContentRect:NSMakeRect(0, 0, 120, 80)
                                                       styleMask:NSWindowStyleMaskBorderless
                                                         backing:NSBackingStoreBuffered
                                                           defer:NO];
        void*     native       = (__bridge void*)window;
        Display   selected;
        bool      onPrimary = false;
        if (MoveWindowToPrimaryDisplay(native) != DisplayStatus::OK ||
            IsWindowOnPrimaryDisplay(onPrimary, native) != DisplayStatus::OK || !onPrimary ||
            GetWindowDisplay(selected, native) != DisplayStatus::OK ||
            selected.id_ != primary.id_) {
            return 2;
        }

        /*
         * Drive three real refreshes and stop from the main-thread callback.
         */
        Animation loop;
        int       ticks = 0;
        bool      valid = true;
        loop.Start(
            [&](double now, double delta) {
                valid = valid && NSThread.isMainThread && now > 0 &&
                        (ticks == 0 ? delta == 0 : delta >= 0);
                if (++ticks == 3) {
                    loop.Stop();
                }
            },
            native);

        /*
         * Bound the event loop so a lost notification fails the test.
         */
        double  time     = 0;
        auto    frame    = RequestAnimationFrame([&](double value) { time = value; }, native);
        NSDate* deadline = [NSDate dateWithTimeIntervalSinceNow:2];
        while ((loop.IsRunning() || GetAnimationFrameStatus(frame) == FrameState::PENDING ||
                GetAnimationFrameStatus(defaultFrame) == FrameState::PENDING) &&
               deadline.timeIntervalSinceNow > 0) {
            [NSRunLoop.mainRunLoop runUntilDate:[NSDate dateWithTimeIntervalSinceNow:0.01]];
        }
        if (!valid || ticks != 3 || loop.State() != FrameState::CANCELLED) {
            return 6;
        }
        return time > 0 && GetAnimationFrameStatus(defaultFrame) == FrameState::COMPLETED &&
                       GetAnimationFrameStatus(frame) == FrameState::COMPLETED
                   ? 0
                   : 3;
    }
}
