/**
 * @file test-window-tracking.mm
 * @brief Verifies that AppKit tracking on a real window delivers Common work.
 */

#include "../event-looper-pressure.h"

#include <cstdio>

#import <AppKit/AppKit.h>

namespace {

using namespace XOS::Common;

/**
 * @brief Check that a callback is running inside AppKit's mouse tracking mode.
 */
void CheckTrackingMode() {
    const auto mode = CFRunLoopCopyCurrentMode(CFRunLoopGetCurrent());
    CHECK(mode);
    const bool tracking = CFEqual(mode, (__bridge CFStringRef)NSEventTrackingRunLoopMode);
    CFRelease(mode);
    CHECK(tracking);
}

/**
 * @brief Hold a visible window in AppKit tracking while tasks and timers are delivered.
 */
void CheckTrackedWindow() {
    [NSApplication sharedApplication];
    [NSApp setActivationPolicy:NSApplicationActivationPolicyAccessory];
    [NSApp finishLaunching];
    NSWindow* window =
        [[NSWindow alloc] initWithContentRect:NSMakeRect(0, 0, 420, 180)
                                    styleMask:NSWindowStyleMaskTitled | NSWindowStyleMaskResizable
                                      backing:NSBackingStoreBuffered
                                        defer:NO];
    CHECK(window);
    window.title = @"Common EventLooper Tracking Test";
    [window center];
    [window orderFront:nil];
    const auto trackOne = [&] {
        @autoreleasepool {
            [window nextEventMatchingMask:NSEventMaskLeftMouseDragged | NSEventMaskLeftMouseUp
                                untilDate:[NSDate dateWithTimeIntervalSinceNow:0.05]
                                   inMode:NSEventTrackingRunLoopMode
                                  dequeue:YES];
        }
    };
    // Let AppKit publish the new window before timing delivery to an already-running host.
    trackOne();
    trackOne();

    auto created = EventLooper::Create(EventLooper::Mode::HOST, 32);
    CHECK(created);
    auto&              loop       = *created.GetValue();
    bool               taskFired  = false;
    bool               timerFired = false;
    Deadline::Duration taskDelay{};
    Deadline::Duration timerLate{};
    const auto         runner = EventLooper::CurrentTaskRunner();
    std::thread        probe([&] {
        // Let the main thread enter the native tracking wait before the external post.
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
        const auto posted = Deadline::Clock::now();
        CHECK(runner.TryPost(SequencedTaskRunner::Task([&, posted] {
            CheckTrackingMode();
            taskFired      = true;
            taskDelay      = Deadline::Clock::now() - posted;
            const auto due = Deadline::After(std::chrono::milliseconds(5)).GetTimePoint();
            CHECK(Timer::Current()->SetTimeout(
                [&, due] {
                    CheckTrackingMode();
                    timerFired = true;
                    timerLate  = Deadline::Clock::now() - due;
                },
                5));
        })));
    });
    // The normal AppKit pump is not running here. Measure wake latency before filling the queues.
    const auto trackUntil = [&](const auto& done) {
        const auto limit = Deadline::After(std::chrono::seconds(45));
        while (!done() && !limit.IsExpired()) {
            trackOne();
        }
        CHECK(done());
    };
    trackUntil([&] { return timerFired; });
    probe.join();
    CHECK(taskFired && timerFired);
    CHECK(taskDelay < std::chrono::milliseconds(250) && timerLate < std::chrono::milliseconds(250));
    using Micros = std::chrono::duration<double, std::micro>;
    std::printf(
        "APPKIT_TRACKING task_us=%.0f timer_late_us=%.0f\n",
        Micros(taskDelay).count(),
        Micros(timerLate).count());
    Tests::CheckEventLooperPressure(loop, trackUntil);
    [window orderOut:nil];
}

}  // namespace

/**
 * @brief Run the visible-window tracking regression on the AppKit main thread.
 * @return Zero on success.
 */
int main() {
    @autoreleasepool {
        CheckTrackedWindow();
    }
    return 0;
}
