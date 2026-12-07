/**
 * @file macos.mm
 * @brief Receives Quartz input through a listen-only session event tap.
 */

#include "session.h"

#include "keys.h"

#import <Carbon/Carbon.h>
#import <CoreGraphics/CoreGraphics.h>
#import <IOKit/hidsystem/IOLLEvent.h>

#include <memory>
#include <type_traits>

namespace XOS::Hooker::Detail {

namespace {

/**
 * @brief Resolve a flags-changed event using left and right modifier bits.
 * @param event Quartz event carrying the post-change flags.
 * @param key Quartz virtual keycode of the modifier that changed.
 * @return True when the modifier is active, or empty for an unknown flag key.
 */
[[nodiscard]] std::optional<bool> ReadModifier(CGEventRef event, CGKeyCode key) noexcept {
    const auto flags = CGEventGetFlags(event);

    // Device bits distinguish a release when the opposite-side modifier is still down.
    switch (key) {
    case kVK_Shift:        return (flags & NX_DEVICELSHIFTKEYMASK) != 0;
    case kVK_RightShift:   return (flags & NX_DEVICERSHIFTKEYMASK) != 0;
    case kVK_Control:      return (flags & NX_DEVICELCTLKEYMASK) != 0;
    case kVK_RightControl: return (flags & NX_DEVICERCTLKEYMASK) != 0;
    case kVK_Option:       return (flags & NX_DEVICELALTKEYMASK) != 0;
    case kVK_RightOption:  return (flags & NX_DEVICERALTKEYMASK) != 0;
    case kVK_Command:      return (flags & NX_DEVICELCMDKEYMASK) != 0;
    case kVK_RightCommand: return (flags & NX_DEVICERCMDKEYMASK) != 0;
    case kVK_CapsLock:     return (flags & kCGEventFlagMaskAlphaShift) != 0;
    case kVK_Function:     return (flags & kCGEventFlagMaskSecondaryFn) != 0;
    default:               return std::nullopt;
    }
}

/**
 * @brief Convert Quartz input to an event suitable for the public stream.
 * @param type Quartz event type from the registered mask.
 * @param native Valid Quartz input record, borrowed for the duration of this call.
 * @return A normalized event, or empty for an unknown notification.
 */
[[nodiscard]] std::optional<Event> Translate(CGEventType type, CGEventRef native) noexcept {
    Event event;
    switch (type) {
    case kCGEventKeyDown:
    case kCGEventKeyUp:
    case kCGEventFlagsChanged: {
        const auto key =
            static_cast<CGKeyCode>(CGEventGetIntegerValueField(native, kCGKeyboardEventKeycode));
        const auto pressed = type == kCGEventFlagsChanged ? ReadModifier(native, key)
                                                          : std::optional(type == kCGEventKeyDown);
        if (!pressed) {
            return std::nullopt;
        }
        event.type_     = *pressed ? EventType::KEY_DOWN : EventType::KEY_UP;
        event.key_code_ = key;
        event.key_      = TranslateQuartzKey(key);
        return event;
    }
    case kCGEventLeftMouseDown:
    case kCGEventRightMouseDown:
    case kCGEventOtherMouseDown:    event.type_ = EventType::MOUSE_DOWN; break;
    case kCGEventLeftMouseUp:
    case kCGEventRightMouseUp:
    case kCGEventOtherMouseUp:      event.type_ = EventType::MOUSE_UP; break;
    case kCGEventMouseMoved:
    case kCGEventLeftMouseDragged:
    case kCGEventRightMouseDragged:
    case kCGEventOtherMouseDragged: event.type_ = EventType::MOUSE_MOVE; break;
    case kCGEventScrollWheel:
        event.type_ = EventType::MOUSE_SCROLL;
        if (CGEventGetIntegerValueField(native, kCGScrollWheelEventIsContinuous)) {
            event.scroll_unit_ = ScrollUnit::PIXELS;
            event.scroll_x_ =
                -CGEventGetDoubleValueField(native, kCGScrollWheelEventPointDeltaAxis2);
            event.scroll_y_ =
                CGEventGetDoubleValueField(native, kCGScrollWheelEventPointDeltaAxis1);
        } else {
            event.scroll_x_ =
                -CGEventGetDoubleValueField(native, kCGScrollWheelEventFixedPtDeltaAxis2);
            event.scroll_y_ =
                CGEventGetDoubleValueField(native, kCGScrollWheelEventFixedPtDeltaAxis1);
        }
        break;
    default: return std::nullopt;
    }

    // Quartz numbers mouse buttons from zero. The public stream starts at one.
    if (event.type_ == EventType::MOUSE_DOWN || event.type_ == EventType::MOUSE_UP) {
        event.button_ = static_cast<std::uint32_t>(
                            CGEventGetIntegerValueField(native, kCGMouseEventButtonNumber)) +
                        1;
    }
    const CGPoint point = CGEventGetLocation(native);
    event.position_     = Point{point.x, point.y};
    return event;
}

/**
 * @brief Forward Quartz input while keeping the event tap responsive.
 * @param proxy Unused event-tap proxy supplied by Quartz.
 * @param type Event type or tap state notification.
 * @param native Borrowed Quartz event. May be null for tap state notifications.
 * @param opaque Worker-owned capture session.
 * @return The original event, preserving the system input stream.
 */
CGEventRef
OnEvent(CGEventTapProxy proxy, CGEventType type, CGEventRef native, void* opaque) noexcept {
    static_cast<void>(proxy);
    auto& session = *static_cast<Session*>(opaque);
    if (type == kCGEventTapDisabledByTimeout || type == kCGEventTapDisabledByUserInput) {
        // An interrupted tap can lose key transitions. End the stream so callers can reset state.
        CFRunLoopStop(CFRunLoopGetCurrent());
    } else if (native) {
        if (const auto event = Translate(type, native)) {
            session.Publish(*event);
        }
    }
    return native;
}

}  // namespace

/**
 * @brief Observe the interactive Quartz session on a private Core Foundation run loop.
 * @param session Worker state used for readiness, stop checks, and input dispatch.
 * @return Permission, installation, disconnect, or stop status after native cleanup.
 */
Error Run(Session& session) noexcept {
    // Preflight is non-interactive so the host can choose when to request permission.
    if (__builtin_available(macOS 10.15, *)) {
        if (!CGPreflightListenEventAccess()) {
            return {
                ErrorCode::PERMISSION_DENIED,
                "Allow this application in macOS Privacy & Security > Input Monitoring."};
        }
    }

    constexpr CGEventMask kKeyboardMask = CGEventMaskBit(kCGEventKeyDown) |
                                          CGEventMaskBit(kCGEventKeyUp) |
                                          CGEventMaskBit(kCGEventFlagsChanged);
    constexpr CGEventMask kMouseMask =
        CGEventMaskBit(kCGEventMouseMoved) | CGEventMaskBit(kCGEventLeftMouseDown) |
        CGEventMaskBit(kCGEventLeftMouseUp) | CGEventMaskBit(kCGEventRightMouseDown) |
        CGEventMaskBit(kCGEventRightMouseUp) | CGEventMaskBit(kCGEventOtherMouseDown) |
        CGEventMaskBit(kCGEventOtherMouseUp) | CGEventMaskBit(kCGEventLeftMouseDragged) |
        CGEventMaskBit(kCGEventRightMouseDragged) | CGEventMaskBit(kCGEventOtherMouseDragged) |
        CGEventMaskBit(kCGEventScrollWheel);
    const auto        devices = session.GetDevices();
    const CGEventMask mask    = (devices != Devices::MOUSE ? kKeyboardMask : 0) |
                             (devices != Devices::KEYBOARD ? kMouseMask : 0);

    // Dispose of the run loop source before releasing its underlying event tap.
    const std::unique_ptr<std::remove_pointer_t<CFMachPortRef>, decltype(&CFRelease)> tap(
        CGEventTapCreate(
            kCGSessionEventTap,
            kCGTailAppendEventTap,
            kCGEventTapOptionListenOnly,
            mask,
            OnEvent,
            &session),
        CFRelease);
    if (!tap) {
        return {
            ErrorCode::SESSION_UNAVAILABLE,
            "Could not open a Quartz event tap. Run within the interactive macOS session and check "
            "Input Monitoring."};
    }
    const std::unique_ptr<std::remove_pointer_t<CFRunLoopSourceRef>, decltype(&CFRelease)> source(
        CFMachPortCreateRunLoopSource(kCFAllocatorDefault, tap.get(), 0), CFRelease);
    if (!source) {
        return {ErrorCode::RESOURCE_EXHAUSTED, "Could not allocate the Quartz run loop source."};
    }

    const auto loop = CFRunLoopGetCurrent();
    CFRunLoopAddSource(loop, source.get(), kCFRunLoopDefaultMode);
    CGEventTapEnable(tap.get(), true);
    if (CGEventTapIsEnabled(tap.get())) {
        session.SetReady();
    } else {
        CFRunLoopRemoveSource(loop, source.get(), kCFRunLoopDefaultMode);
        return {ErrorCode::SESSION_UNAVAILABLE, "Quartz rejected input tap activation."};
    }

    // Bounded waits let Stop() join without accessing this worker's Core Foundation objects.
    while (!session.IsStopping() && CGEventTapIsEnabled(tap.get())) {
        const auto result =
            CFRunLoopRunInMode(kCFRunLoopDefaultMode, kStopIntervalMs / 1000.0, false);
        if (result == kCFRunLoopRunFinished || result == kCFRunLoopRunStopped) {
            break;
        }
    }

    CFRunLoopRemoveSource(loop, source.get(), kCFRunLoopDefaultMode);
    CFMachPortInvalidate(tap.get());
    if (session.IsStopping()) {
        return kStopped;
    }
    return {
        ErrorCode::BACKEND_DISCONNECTED,
        "Quartz input monitoring ended. Check the desktop session and Input Monitoring."};
}

}  // namespace XOS::Hooker::Detail
