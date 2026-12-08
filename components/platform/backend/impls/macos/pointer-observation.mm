/**
 * @file pointer-observation.mm
 * @brief Reads macOS desktop coordinates and observes input without intercepting it.
 */

#include "../../pointer-internal.h"
#include "../../backend-internal.h"
#include "../../desktop-internal.h"

#import <CoreGraphics/CoreGraphics.h>

#include <future>
#include <thread>

namespace XOS::Platform::Internal {
namespace {

/**
 * @brief Events which carry a new pointer location, including dragging.
 */
constexpr CGEventMask kMotion =
    CGEventMaskBit(kCGEventMouseMoved) | CGEventMaskBit(kCGEventLeftMouseDragged) |
    CGEventMaskBit(kCGEventRightMouseDragged) | CGEventMaskBit(kCGEventOtherMouseDragged);

/**
 * @brief Maps a CoreGraphics button number to its common mouse identity.
 * @param button Number reported by the native event.
 * @return Portable button identity.
 */
GlobalMouseButton MouseButton(std::uint32_t button) {
    switch (button) {
    case kCGMouseButtonLeft:   return GlobalMouseButton::LEFT;
    case kCGMouseButtonRight:  return GlobalMouseButton::RIGHT;
    case kCGMouseButtonCenter: return GlobalMouseButton::MIDDLE;
    case 3:                    return GlobalMouseButton::BACK;
    case 4:                    return GlobalMouseButton::FORWARD;
    default:                   return GlobalMouseButton::OTHER;
    }
}

/**
 * @brief Copies the event fields needed by the global input API.
 * @param type CoreGraphics event type selected by the listener.
 * @param event Borrowed CoreGraphics event.
 * @return Input notification without any text or composition data.
 */
GlobalInputEvent ReadEvent(CGEventType type, CGEventRef event) {
    if (type == kCGEventKeyDown || type == kCGEventKeyUp || type == kCGEventFlagsChanged) {
        auto kind = GlobalInputEventKind::MODIFIERS_CHANGED;
        if (type != kCGEventFlagsChanged) {
            kind = type == kCGEventKeyDown ? GlobalInputEventKind::KEY_PRESSED
                                           : GlobalInputEventKind::KEY_RELEASED;
        }
        return {
            .kind_        = kind,
            .native_code_ = static_cast<std::uint32_t>(
                CGEventGetIntegerValueField(event, kCGKeyboardEventKeycode)),
            .native_modifiers_ = CGEventGetFlags(event)};
    }
    const auto       location = CGEventGetLocation(event);
    GlobalInputEvent input{
        .kind_     = GlobalInputEventKind::POINTER_MOVED,
        .position_ = PointerPosition{location.x, location.y}
    };
    if (type == kCGEventScrollWheel) {
        input.kind_     = GlobalInputEventKind::SCROLLED;
        input.scroll_x_ = -CGEventGetDoubleValueField(event, kCGScrollWheelEventFixedPtDeltaAxis2);
        input.scroll_y_ = CGEventGetDoubleValueField(event, kCGScrollWheelEventFixedPtDeltaAxis1);
    } else if (!(CGEventMaskBit(type) & kMotion)) {
        input.kind_        = type == kCGEventLeftMouseDown || type == kCGEventRightMouseDown ||
                              type == kCGEventOtherMouseDown
                                 ? GlobalInputEventKind::MOUSE_BUTTON_PRESSED
                                 : GlobalInputEventKind::MOUSE_BUTTON_RELEASED;
        input.native_code_ = static_cast<std::uint32_t>(
            CGEventGetIntegerValueField(event, kCGMouseEventButtonNumber));
        input.button_ = MouseButton(input.native_code_);
    }
    return input;
}

/**
 * @brief Owns a listen-only input event tap on a dedicated CFRunLoop.
 */
class MacInputObservation final {
public:

    /**
     * @brief Starts the event tap and confirms whether the desktop granted access.
     * @param mask CoreGraphics events this subscription is allowed to receive.
     * @param signal Internal input event callback.
     * @return The running tap, or null when the operating system did not install it.
     */
    static std::shared_ptr<MacInputObservation> Start(
        CGEventMask         mask,
        GlobalInputCallback signal) {
        auto watch     = std::make_shared<MacInputObservation>();
        watch->signal_ = std::move(signal);
        std::promise<bool> started;
        auto               ready = started.get_future();
        watch->thread_ =
            std::thread([instance = watch.get(), mask, started = std::move(started)]() mutable {
                instance->Run(mask, started);
            });
        return ready.get() ? watch : nullptr;
    }

    /**
     * @brief Stops the dedicated run loop before releasing its retained reference.
     */
    ~MacInputObservation() {
        if (thread_.joinable()) {
            if (run_loop_) {
                const auto loop = run_loop_;
                CFRunLoopPerformBlock(loop, kCFRunLoopDefaultMode, ^{
                  CFRunLoopStop(loop);
                });
                CFRunLoopWakeUp(loop);
            }
            thread_.join();
        }
        if (run_loop_) {
            CFRelease(run_loop_);
        }
    }

private:

    /**
     * @brief Relays events without altering them and reports a permanently disabled tap.
     * @param type CoreGraphics event category.
     * @param event Borrowed native input event.
     * @param context Owning observation registered with CoreGraphics.
     * @return The original event, unchanged.
     */
    static CGEventRef Observe(CGEventTapProxy, CGEventType type, CGEventRef event, void* context) {
        auto& watch = *static_cast<MacInputObservation*>(context);
        if (type == kCGEventTapDisabledByTimeout) {
            // macOS may suspend a slow listener; restart it while this token still owns the tap.
            CGEventTapEnable(watch.tap_, true);
            if (!CGEventTapIsEnabled(watch.tap_)) {
                watch.signal_({.kind_ = GlobalInputEventKind::SOURCE_LOST});
                CFRunLoopStop(watch.run_loop_);
            } else {
                // A tap that resumes may have missed transitions while the system disabled it.
                watch.signal_({.kind_ = GlobalInputEventKind::EVENTS_DROPPED});
            }
        } else if (type == kCGEventTapDisabledByUserInput) {
            watch.signal_({.kind_ = GlobalInputEventKind::SOURCE_LOST});
            CFRunLoopStop(watch.run_loop_);
        } else {
            watch.signal_(ReadEvent(type, event));
        }
        return event;
    }

    /**
     * @brief Creates the listen-only tap and runs its event loop.
     * @param mask Event categories supplied to CoreGraphics.
     * @param started Receives the tap creation result before the subscription starts reading.
     */
    void Run(CGEventMask mask, std::promise<bool>& started) {
        tap_ = CGEventTapCreate(
            kCGSessionEventTap,
            kCGTailAppendEventTap,
            kCGEventTapOptionListenOnly,
            mask,
            Observe,
            this);
        if (!tap_) {
            started.set_value(false);
            return;
        }
        const auto source = CFMachPortCreateRunLoopSource(kCFAllocatorDefault, tap_, 0);
        if (!source) {
            CFRelease(tap_);
            started.set_value(false);
            return;
        }
        run_loop_ = CFRunLoopGetCurrent();
        CFRetain(run_loop_);
        CFRunLoopAddSource(run_loop_, source, kCFRunLoopDefaultMode);
        CGEventTapEnable(tap_, true);
        started.set_value(true);
        CFRunLoopRun();
        CFMachPortInvalidate(tap_);
        CFRunLoopRemoveSource(run_loop_, source, kCFRunLoopDefaultMode);
        CFRelease(source);
        CFRelease(tap_);
    }

    // The run loop is held until the listening thread has joined. The tap is used on that thread.
    CFRunLoopRef        run_loop_ = nullptr;
    CFMachPortRef       tap_      = nullptr;
    GlobalInputCallback signal_;
    std::thread         thread_;
};

}  // namespace

/**
 * @brief Reads the current pointer location from the desktop session.
 * @return Global desktop coordinates or a native availability error.
 */
Result<PointerPosition> ReadNativePointerPosition() {
    const auto event = CGEventCreate(nullptr);
    if (!event) {
        return Error{ErrorCode::UNAVAILABLE, "macOS could not read the desktop pointer"};
    }
    const auto position = CGEventGetLocation(event);
    CFRelease(event);
    return PointerPosition{position.x, position.y};
}

/**
 * @brief Reports the preferred observation mode before a subscription attaches.
 * @return Native notifications with sampling when available, or sampling alone.
 */
ObservationSource NativePointerObservationSource() {
    if (@available(macOS 10.15, *)) {
        if (!CGPreflightListenEventAccess()) {
            return ObservationSource::SAMPLED;
        }
    }
    return ObservationSource::NATIVE_AND_SAMPLED;
}

/**
 * @brief Registers a native listener for pointer movement within the desktop session.
 * @param signal Wake callback for the owning status worker.
 * @return Native observation token, or an empty token when registration is unavailable.
 */
NativeObservation ObserveNativePointer(SignalStatus signal) {
    if (NativePointerObservationSource() == ObservationSource::SAMPLED) {
        return {};
    }
    auto watch = MacInputObservation::Start(
        kMotion, [signal = std::move(signal)](const GlobalInputEvent& event) {
            signal(
                event.kind_ == GlobalInputEventKind::SOURCE_LOST ? StatusSignal::SOURCE_LOST
                                                                 : StatusSignal::REFRESH);
        });
    return watch ? NativeObservation{ObservationSource::NATIVE_AND_SAMPLED, std::move(watch)}
                 : NativeObservation{};
}

/**
 * @brief Checks existing macOS Input Monitoring authorization without prompting.
 * @return Available or authorization required.
 */
Availability QueryNativeGlobalInput() {
    if (@available(macOS 10.15, *)) {
        return CGPreflightListenEventAccess() ? Availability::AVAILABLE
                                              : Availability::AUTHORIZATION_REQUIRED;
    }
    return Availability::AVAILABLE;
}

/**
 * @brief Opens a read-only macOS tap for the requested device classes.
 * @param device Input devices to observe.
 * @param signal Internal input callback.
 * @return An owning tap or an access or registration error.
 */
Result<std::shared_ptr<void>> ObserveNativeGlobalInput(
    GlobalInputDevice   device,
    GlobalInputCallback signal) {
    if (QueryNativeGlobalInput() == Availability::AUTHORIZATION_REQUIRED) {
        return Error{ErrorCode::PERMISSION_DENIED, "macOS Input Monitoring permission is required"};
    }
    CGEventMask mask = 0;
    if (device != GlobalInputDevice::MOUSE) {
        mask |= CGEventMaskBit(kCGEventKeyDown) | CGEventMaskBit(kCGEventKeyUp) |
                CGEventMaskBit(kCGEventFlagsChanged);
    }
    if (device != GlobalInputDevice::KEYBOARD) {
        mask |= kMotion | CGEventMaskBit(kCGEventLeftMouseDown) |
                CGEventMaskBit(kCGEventLeftMouseUp) | CGEventMaskBit(kCGEventRightMouseDown) |
                CGEventMaskBit(kCGEventRightMouseUp) | CGEventMaskBit(kCGEventOtherMouseDown) |
                CGEventMaskBit(kCGEventOtherMouseUp) | CGEventMaskBit(kCGEventScrollWheel);
    }
    auto watch = MacInputObservation::Start(mask, std::move(signal));
    if (!watch) {
        return Unavailable("macOS could not install a desktop input listener");
    }
    return std::shared_ptr<void>(std::move(watch));
}

}  // namespace XOS::Platform::Internal
