/**
 * @file pointer-observation.cc
 * @brief Observes desktop input and reads pointer coordinates through Win32.
 */

#include "../../pointer-internal.h"
#include "../../backend-internal.h"
#include "../../desktop-internal.h"

#include <windows.h>

#include <atomic>
#include <future>
#include <thread>

namespace XOS::Platform::Internal {
namespace {

/**
 * @brief Exposes the signal of the current hook thread to the native callbacks.
 */
thread_local const GlobalInputCallback* inputSignal = nullptr;

/**
 * @brief Converts a mouse notification to the portable event format.
 * @param message Native mouse message.
 * @param input Native hook fields.
 * @return Normalized event, or no event for an unrelated message.
 */
std::optional<GlobalInputEvent> MouseEvent(WPARAM message, const MSLLHOOKSTRUCT& input) {
    GlobalInputEvent event{
        .kind_ = GlobalInputEventKind::POINTER_MOVED,
        .position_ =
            PointerPosition{static_cast<double>(input.pt.x), static_cast<double>(input.pt.y)}
    };
    switch (message) {
    case WM_MOUSEMOVE:   return event;
    case WM_MOUSEWHEEL:
    case WM_MOUSEHWHEEL: {
        event.kind_ = GlobalInputEventKind::SCROLLED;
        const double delta =
            static_cast<std::int16_t>(HIWORD(input.mouseData)) / static_cast<double>(WHEEL_DELTA);
        (message == WM_MOUSEWHEEL ? event.scroll_y_ : event.scroll_x_) = delta;
        return event;
    }
    case WM_LBUTTONDOWN:
    case WM_LBUTTONUP:
        event.button_      = GlobalMouseButton::LEFT;
        event.native_code_ = VK_LBUTTON;
        break;
    case WM_RBUTTONDOWN:
    case WM_RBUTTONUP:
        event.button_      = GlobalMouseButton::RIGHT;
        event.native_code_ = VK_RBUTTON;
        break;
    case WM_MBUTTONDOWN:
    case WM_MBUTTONUP:
        event.button_      = GlobalMouseButton::MIDDLE;
        event.native_code_ = VK_MBUTTON;
        break;
    case WM_XBUTTONDOWN:
    case WM_XBUTTONUP:
        event.button_      = HIWORD(input.mouseData) == XBUTTON1 ? GlobalMouseButton::BACK
                                                                 : GlobalMouseButton::FORWARD;
        event.native_code_ = event.button_ == GlobalMouseButton::BACK ? VK_XBUTTON1 : VK_XBUTTON2;
        break;
    default: return std::nullopt;
    }
    event.kind_ = message == WM_LBUTTONDOWN || message == WM_RBUTTONDOWN ||
                          message == WM_MBUTTONDOWN || message == WM_XBUTTONDOWN
                      ? GlobalInputEventKind::MOUSE_BUTTON_PRESSED
                      : GlobalInputEventKind::MOUSE_BUTTON_RELEASED;
    return event;
}

/**
 * @brief Relays mouse notifications and passes the input through the Win32 hook chain.
 * @param code Hook dispatch status.
 * @param message Native mouse message.
 * @param input Borrowed hook event supplied by Win32.
 * @return The result of the next hook.
 */
LRESULT CALLBACK MouseProcedure(int code, WPARAM message, LPARAM input) {
    if (code == HC_ACTION && inputSignal) {
        const auto event = MouseEvent(message, *reinterpret_cast<const MSLLHOOKSTRUCT*>(input));
        if (event) {
            (*inputSignal)(*event);
        }
    }
    return CallNextHookEx(nullptr, code, message, input);
}

/**
 * @brief Relays key transitions without intercepting or interpreting key input.
 * @param code Hook dispatch status.
 * @param message Native keyboard message.
 * @param input Borrowed hook event supplied by Win32.
 * @return The result of the next hook.
 */
LRESULT CALLBACK KeyboardProcedure(int code, WPARAM message, LPARAM input) {
    if (code == HC_ACTION && inputSignal) {
        const bool pressed  = message == WM_KEYDOWN || message == WM_SYSKEYDOWN;
        const bool released = message == WM_KEYUP || message == WM_SYSKEYUP;
        if (pressed || released) {
            const auto& key = *reinterpret_cast<const KBDLLHOOKSTRUCT*>(input);
            (*inputSignal)(
                {.kind_        = pressed ? GlobalInputEventKind::KEY_PRESSED
                                         : GlobalInputEventKind::KEY_RELEASED,
                 .native_code_ = key.vkCode});
        }
    }
    return CallNextHookEx(nullptr, code, message, input);
}

/**
 * @brief Owns low-level input hooks and the message thread they require.
 */
class WindowsInputObservation final {
public:

    /**
     * @brief Creates the thread and confirms all requested hooks are installed.
     * @param device Input devices to register.
     * @param signal Internal callback that hands events to a worker.
     * @return Running native token or the error returned by Win32.
     */
    static Result<std::shared_ptr<void>> Start(
        GlobalInputDevice   device,
        GlobalInputCallback signal) {
        auto                watch = std::make_shared<WindowsInputObservation>();
        std::promise<DWORD> confirmation;
        auto                ready = confirmation.get_future();
        watch->thread_            = std::thread([instance = watch.get(),
                                      device,
                                      signal       = std::move(signal),
                                      confirmation = std::move(confirmation)]() mutable {
            instance->Run(device, signal, confirmation);
        });
        const auto error          = ready.get();
        if (error != ERROR_SUCCESS) {
            return Error{
                error == ERROR_ACCESS_DENIED ? ErrorCode::PERMISSION_DENIED
                                             : ErrorCode::UNAVAILABLE,
                "Windows could not install the required desktop input hooks"};
        }
        return std::shared_ptr<void>(std::move(watch));
    }

    /**
     * @brief Stops the message loop and waits for the hooks to unregister.
     */
    ~WindowsInputObservation() {
        if (thread_.joinable()) {
            if (const auto id = thread_id_.load()) {
                PostThreadMessageW(id, WM_QUIT, 0, 0);
            }
            thread_.join();
        }
    }

private:

    /**
     * @brief Installs all requested hooks or rolls back the registration.
     * @param device Input devices to observe.
     * @param signal Callback valid while the hooks run on this thread.
     * @param ready Receives zero on success or the native error on failure.
     */
    void
    Run(GlobalInputDevice device, const GlobalInputCallback& signal, std::promise<DWORD>& ready) {
        MSG message{};
        PeekMessageW(&message, nullptr, 0, 0, PM_NOREMOVE);
        inputSignal         = &signal;
        const auto module   = GetModuleHandleW(nullptr);
        const bool keyboard = device != GlobalInputDevice::MOUSE;
        const bool mouse    = device != GlobalInputDevice::KEYBOARD;
        const auto keyHook =
            keyboard ? SetWindowsHookExW(WH_KEYBOARD_LL, KeyboardProcedure, module, 0) : nullptr;
        if (keyboard && !keyHook) {
            const auto error = GetLastError();
            inputSignal      = nullptr;
            ready.set_value(error ? error : ERROR_GEN_FAILURE);
            return;
        }
        const auto mouseHook =
            mouse ? SetWindowsHookExW(WH_MOUSE_LL, MouseProcedure, module, 0) : nullptr;
        if (mouse && !mouseHook) {
            const auto error = GetLastError();
            if (keyHook) {
                UnhookWindowsHookEx(keyHook);
            }
            inputSignal = nullptr;
            ready.set_value(error ? error : ERROR_GEN_FAILURE);
            return;
        }
        thread_id_.store(GetCurrentThreadId());
        ready.set_value(ERROR_SUCCESS);
        int result = 0;
        while ((result = GetMessageW(&message, nullptr, 0, 0)) > 0) {
            DispatchMessageW(&message);
        }
        if (mouseHook) {
            UnhookWindowsHookEx(mouseHook);
        }
        if (keyHook) {
            UnhookWindowsHookEx(keyHook);
        }
        inputSignal = nullptr;
        thread_id_.store(0);
        if (result < 0) {
            signal({.kind_ = GlobalInputEventKind::SOURCE_LOST});
        }
    }

    // Publishes the queue's identity only while cancellation can address it.
    std::atomic<DWORD> thread_id_ = 0;
    std::thread        thread_;
};

}  // namespace

/**
 * @brief Checks whether Windows exposes an interactive input desktop.
 * @return Available when the current session can open that desktop.
 */
Availability QueryNativeGlobalInput() {
    const auto desktop = OpenInputDesktop(0, FALSE, DESKTOP_READOBJECTS);
    if (!desktop) {
        return Availability::UNAVAILABLE;
    }
    CloseDesktop(desktop);
    return Availability::AVAILABLE;
}

/**
 * @brief Installs read-only Windows input hooks for the selected devices.
 * @param device Input devices to observe.
 * @param signal Thread-safe input callback.
 * @return Native token or registration error.
 */
Result<std::shared_ptr<void>> ObserveNativeGlobalInput(
    GlobalInputDevice   device,
    GlobalInputCallback signal) {
    if (QueryNativeGlobalInput() != Availability::AVAILABLE) {
        return Unavailable("Windows input hooks require an interactive desktop");
    }
    return WindowsInputObservation::Start(device, std::move(signal));
}

/**
 * @brief Reads the current pointer location from the desktop session.
 * @return Global desktop coordinates or a native availability error.
 */
Result<PointerPosition> ReadNativePointerPosition() {
    POINT point{};
    if (!GetPhysicalCursorPos(&point)) {
        return Error{ErrorCode::UNAVAILABLE, "Windows could not read the current desktop pointer"};
    }
    return PointerPosition{static_cast<double>(point.x), static_cast<double>(point.y)};
}

/**
 * @brief Reports the preferred observation mode before a subscription attaches.
 * @return Native notifications with sampling when available, or sampling alone.
 */
ObservationSource NativePointerObservationSource() {
    return ObservationSource::NATIVE_AND_SAMPLED;
}

/**
 * @brief Wakes the pointer worker on native movement without delivering other input.
 * @param signal Status worker wake callback.
 * @return Native observation token, or an empty token on failure.
 */
NativeObservation ObserveNativePointer(SignalStatus signal) {
    auto watch = WindowsInputObservation::Start(
        GlobalInputDevice::MOUSE, [signal = std::move(signal)](const GlobalInputEvent& event) {
            if (event.kind_ == GlobalInputEventKind::POINTER_MOVED) {
                signal(StatusSignal::REFRESH);
            } else if (event.kind_ == GlobalInputEventKind::SOURCE_LOST) {
                signal(StatusSignal::SOURCE_LOST);
            }
        });
    if (auto* registration = std::get_if<std::shared_ptr<void>>(&watch)) {
        return {ObservationSource::NATIVE_AND_SAMPLED, std::move(*registration)};
    }
    return {};
}

}  // namespace XOS::Platform::Internal
