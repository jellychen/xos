/**
 * @file application.mm
 * @brief Implements the AppKit event pump and display enumeration.
 */

#include "../desktop-backend.h"

#include "appkit-window.h"

#include "../../../../../common/functional/scope-exit.h"
#include "../../../../../common/thread/backend/apple/run-loop.h"

#include <exception>
#include <utility>

#import <AppKit/AppKit.h>
#import <CoreGraphics/CoreGraphics.h>

namespace XOS::UI::Detail {
namespace {

/**
 * @brief Hosts the application within the shared AppKit event loop.
 */
class AppKitBackend final : public DesktopBackend {
public:

    /**
     * @brief Identify this native backend.
     * @return The AppKit backend kind.
     */
    BackendKind GetKind() const noexcept override {
        return BackendKind::APPKIT;
    }

    /**
     * @brief Enumerate AppKit screens with top-left desktop coordinates from Core Graphics.
     * @return Current screens and maximum display refresh rates.
     */
    std::vector<Screen> GetScreens() const override {
        @autoreleasepool {
            std::vector<Screen> screens;
            for (NSScreen* native in NSScreen.screens) {
                NSNumber*  number = native.deviceDescription[@"NSScreenNumber"];
                const auto id     = number.unsignedIntValue;
                const auto bounds = CGDisplayBounds(id);
                Screen     screen;
                screen.id_ = id;
                if (@available(macOS 10.15, *)) {
                    screen.name_ = native.localizedName.UTF8String ?: "";
                }
                screen.x_      = static_cast<int>(bounds.origin.x);
                screen.y_      = static_cast<int>(bounds.origin.y);
                screen.width_  = static_cast<int>(bounds.size.width);
                screen.height_ = static_cast<int>(bounds.size.height);
                screen.scale_  = static_cast<float>(native.backingScaleFactor);
                if (@available(macOS 12, *)) {
                    screen.refresh_hz_ = static_cast<float>(native.maximumFramesPerSecond);
                }
                screens.push_back(std::move(screen));
            }
            return screens;
        }
    }

    /**
     * @brief Show a native AppKit window.
     * @param options Initial window configuration.
     * @return Owned native window.
     */
    std::shared_ptr<Window> OpenWindow(const WindowOptions& options) override {
        @autoreleasepool {
            auto window = std::make_shared<AppKitWindow>(options);
            return window->IsValid() ? window : nullptr;
        }
    }

    /**
     * @brief Bind the application dispatcher to the current AppKit run loop.
     * @param callback Receiver for UI work, or empty to detach before native teardown.
     */
    void SetWorkHandler(std::function<void()> callback) override {
        if (!callback) {
            work_ticket_.Cancel();
            work_deadline_.reset();
        }
        work_handler_ = std::move(callback);
    }

    /**
     * @brief Coalesce UI wakeups on Common's source in default and tracking modes.
     * @param due Earliest eligible monotonic time.
     */
    void ScheduleWork(XOS::Common::Deadline::TimePoint due) noexcept override {
        if (!work_handler_ || (work_deadline_ && *work_deadline_ <= due)) {
            return;
        }
        auto ticket = work_loop_.TryPostCancelableAt(
            XOS::Common::AppleRunLoop::Task([this] { HandleWork(); }), due);
        if (ticket) {
            work_ticket_.Cancel();
            work_ticket_   = std::move(ticket);
            work_deadline_ = due;
        }
    }

    /**
     * @brief Let AppKit drive native events and Common's attached source.
     * @return True after AppKit returns from its event loop.
     */
    bool RunHostLoop() override {
        host_running_  = true;
        host_stopping_ = false;
        const XOS::Common::ScopeExit reset([&]() noexcept { host_running_ = false; });
        [NSApp run];
        RethrowWorkError();
        return true;
    }

    /**
     * @brief End the AppKit run and wake it if it is waiting for a native event.
     */
    void StopHostLoop() noexcept override {
        if (host_running_ && !host_stopping_) {
            host_stopping_ = true;
            [NSApp stop:nil];
            WakeNativePump();
        }
    }

    /**
     * @brief Wait for and dispatch a bounded batch of AppKit events.
     * @param timeout UI event wait budget.
     * @return True while the AppKit event pump is available.
     */
    bool Pump(std::chrono::milliseconds timeout) override {
        @autoreleasepool {
            pumping_ = true;
            const XOS::Common::ScopeExit reset([&]() noexcept { pumping_ = false; });
            constexpr int           kMaxEvents = 64;
            NSDate* until = [NSDate dateWithTimeIntervalSinceNow:timeout.count() / 1000.0];
            for (int index = 0; index < kMaxEvents; ++index) {
                NSEvent* event = [NSApp nextEventMatchingMask:NSEventMaskAny
                                                    untilDate:until
                                                       inMode:NSDefaultRunLoopMode
                                                      dequeue:YES];
                if (!event) {
                    break;
                }
                [NSApp sendEvent:event];
                until = NSDate.distantPast;
            }
            [NSApp updateWindows];
            RethrowWorkError();
            return true;
        }
    }

private:

    /**
     * @brief Process one batch from the Common source and release any bounded native wait.
     */
    void HandleWork() {
        work_deadline_.reset();
        try {
            work_handler_();
        } catch (...) {
            work_error_ = std::current_exception();
            StopHostLoop();
        }
        if (pumping_) {
            WakeNativePump();
        }
    }

    /**
     * @brief Transport a task failure back through the public application run or pump call.
     */
    void RethrowWorkError() {
        if (auto error = std::exchange(work_error_, {})) {
            std::rethrow_exception(std::move(error));
        }
    }

    /**
     * @brief Release an AppKit event wait after work delivered by a Core Foundation source.
     */
    static void WakeNativePump() noexcept {
        [NSApp postEvent:[NSEvent otherEventWithType:NSEventTypeApplicationDefined
                                            location:NSZeroPoint
                                       modifierFlags:0
                                           timestamp:0
                                        windowNumber:0
                                             context:nil
                                             subtype:0
                                               data1:0
                                               data2:0]
                 atStart:YES];
    }

    /**
     * @brief Common source attached to AppKit's native run loop. Two slots allow replacement.
     */
    XOS::Common::AppleRunLoop work_loop_{2};

    /**
     * @brief Application dispatcher used by scheduled Common callbacks.
     */
    std::function<void()> work_handler_;

    /**
     * @brief Ticket for the next scheduled work batch.
     */
    XOS::Common::TaskTicket work_ticket_;

    /**
     * @brief Deadline of the outstanding batch, if one is scheduled.
     */
    std::optional<XOS::Common::Deadline::TimePoint> work_deadline_;

    /**
     * @brief Unhandled application exception to deliver to Run or Pump.
     */
    std::exception_ptr work_error_;

    /**
     * @brief True while AppKit drives the top-level native event loop.
     */
    bool host_running_ = false;

    /**
     * @brief True once the current native run has been asked to stop.
     */
    bool host_stopping_ = false;

    /**
     * @brief True while a caller is waiting for a bounded batch of AppKit events.
     */
    bool pumping_ = false;
};

}

/**
 * @brief Initialize the AppKit desktop session.
 * @param kind Requested backend selection.
 * @return AppKit backend on the main thread, or null otherwise.
 */
std::unique_ptr<DesktopBackend> CreateDesktopBackend(BackendKind kind) {
    if ((kind != BackendKind::AUTOMATIC && kind != BackendKind::APPKIT) || !NSThread.isMainThread) {
        return {};
    }
    @autoreleasepool {
        [NSApplication sharedApplication];
        [NSApp setActivationPolicy:NSApplicationActivationPolicyRegular];
        [NSApp finishLaunching];
    }
    return std::make_unique<AppKitBackend>();
}

}
