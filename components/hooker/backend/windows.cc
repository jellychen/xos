/**
 * @file windows.cc
 * @brief Receives Win32 low-level input on a private message pump.
 */

#include "session.h"

#include "keys.h"

#include <windows.h>
#include <windowsx.h>

#include <memory>
#include <type_traits>

namespace XOS::Hooker::Detail {

namespace {

/**
 * @brief The live session for the installing thread, which owns its Win32 callbacks.
 */
thread_local Session* currentSession = nullptr;

/**
 * @brief Classify Win32 installation and message pump failures.
 * @param message Description of the failed operation.
 * @param native GetLastError() value captured before cleanup.
 * @return A typed error with the original Win32 code.
 */
[[nodiscard]] Error DescribeFailure(std::string_view message, DWORD native) noexcept {
    switch (native) {
    case ERROR_ACCESS_DENIED: return {ErrorCode::PERMISSION_DENIED, message, native};
    case ERROR_REQUIRES_INTERACTIVE_WINDOWSTATION:
        return {ErrorCode::SESSION_UNAVAILABLE, message, native};
    case ERROR_NOT_ENOUGH_MEMORY:
    case ERROR_OUTOFMEMORY:       return {ErrorCode::RESOURCE_EXHAUSTED, message, native};
    default:                      return {ErrorCode::SYSTEM_ERROR, message, native};
    }
}

/**
 * @brief Publish a keyboard event and pass it to the rest of the hook chain.
 * @param code Win32 callback action code.
 * @param message Key message, including system key messages.
 * @param data Address of the borrowed KBDLLHOOKSTRUCT for HC_ACTION.
 * @return The next hook's result.
 */
LRESULT CALLBACK OnKeyboard(int code, WPARAM message, LPARAM data) noexcept {
    if (code == HC_ACTION && currentSession) {
        const auto& key = *reinterpret_cast<const KBDLLHOOKSTRUCT*>(data);
        Event       event;
        event.type_     = (key.flags & LLKHF_UP) ? EventType::KEY_UP : EventType::KEY_DOWN;
        event.key_code_ = key.vkCode;
        // Pause can reuse a scan byte from the keypad. VK_PACKET has no physical position.
        if (key.vkCode != VK_PAUSE && key.vkCode != VK_PACKET) {
            event.key_ = TranslateScanCode(key.scanCode, (key.flags & LLKHF_EXTENDED) != 0);
        }
        currentSession->Publish(event);
    }
    return CallNextHookEx(nullptr, code, message, data);
}

/**
 * @brief Convert a low-level Win32 pointer message and its signed wheel delta.
 * @param message Pointer message from the native hook.
 * @param data Pointer coordinates, wheel delta, and extended button information.
 * @return A normalized event, or empty for a message outside the supported event set.
 */
[[nodiscard]] std::optional<Event> Translate(WPARAM message, const MSLLHOOKSTRUCT& data) noexcept {
    Event event;
    event.position_ = Point{static_cast<double>(data.pt.x), static_cast<double>(data.pt.y)};

    switch (message) {
    case WM_LBUTTONDOWN:
    case WM_LBUTTONUP:   event.button_ = 1; break;
    case WM_RBUTTONDOWN:
    case WM_RBUTTONUP:   event.button_ = 2; break;
    case WM_MBUTTONDOWN:
    case WM_MBUTTONUP:   event.button_ = 3; break;
    case WM_XBUTTONDOWN:
    case WM_XBUTTONUP:
        event.button_ = GET_XBUTTON_WPARAM(data.mouseData) == XBUTTON1 ? 4 : 5;
        break;
    case WM_MOUSEMOVE: event.type_ = EventType::MOUSE_MOVE; return event;
    case WM_MOUSEWHEEL:
        event.type_     = EventType::MOUSE_SCROLL;
        event.scroll_y_ = static_cast<double>(GET_WHEEL_DELTA_WPARAM(data.mouseData)) / WHEEL_DELTA;
        return event;
    case WM_MOUSEHWHEEL:
        event.type_     = EventType::MOUSE_SCROLL;
        event.scroll_x_ = static_cast<double>(GET_WHEEL_DELTA_WPARAM(data.mouseData)) / WHEEL_DELTA;
        return event;
    default: return std::nullopt;
    }

    event.type_ = message == WM_LBUTTONDOWN || message == WM_RBUTTONDOWN ||
                          message == WM_MBUTTONDOWN || message == WM_XBUTTONDOWN
                      ? EventType::MOUSE_DOWN
                      : EventType::MOUSE_UP;
    return event;
}

/**
 * @brief Publish pointer input and pass the original message down the hook chain.
 * @param code Win32 callback action code.
 * @param message Pointer message for HC_ACTION.
 * @param data Address of the borrowed MSLLHOOKSTRUCT for HC_ACTION.
 * @return The next hook's result.
 */
LRESULT CALLBACK OnMouse(int code, WPARAM message, LPARAM data) noexcept {
    if (code == HC_ACTION && currentSession) {
        if (const auto event = Translate(message, *reinterpret_cast<const MSLLHOOKSTRUCT*>(data))) {
            currentSession->Publish(*event);
        }
    }
    return CallNextHookEx(nullptr, code, message, data);
}

}  // namespace

/**
 * @brief Install the selected hooks and run their owning message pump.
 * @param session Producer state borrowed until all registrations have been removed.
 * @return Installation, message pump, desktop shutdown, or caller stop status.
 */
Error Run(Session& session) noexcept {
    using Registration =
        std::unique_ptr<std::remove_pointer_t<HHOOK>, decltype(&UnhookWindowsHookEx)>;

    // Services and batch sessions may otherwise appear to install hooks on invisible desktops.
    USEROBJECTFLAGS station{};
    const HWINSTA   windowStation = GetProcessWindowStation();
    if (!windowStation ||
        !GetUserObjectInformationW(windowStation, UOI_FLAGS, &station, sizeof(station), nullptr)) {
        return DescribeFailure("Could not inspect the Win32 window station.", GetLastError());
    }
    if ((station.dwFlags & WSF_VISIBLE) == 0) {
        return {
            ErrorCode::SESSION_UNAVAILABLE,
            "Start the input hook from an interactive Win32 desktop."};
    }

    // Create this thread's queue before installing callbacks dispatched by Win32 messages.
    MSG message{};
    PeekMessageW(&message, nullptr, 0, 0, PM_NOREMOVE);
    currentSession = &session;

    const HMODULE module = GetModuleHandleW(nullptr);
    Registration  keyboard(nullptr, UnhookWindowsHookEx);
    Registration  mouse(nullptr, UnhookWindowsHookEx);
    const Devices devices = session.GetDevices();
    if (devices != Devices::MOUSE) {
        keyboard.reset(SetWindowsHookExW(WH_KEYBOARD_LL, OnKeyboard, module, 0));
        if (!keyboard) {
            return DescribeFailure(
                "Could not install the Win32 keyboard hook on this desktop.", GetLastError());
        }
    }
    if (devices != Devices::KEYBOARD) {
        mouse.reset(SetWindowsHookExW(WH_MOUSE_LL, OnMouse, module, 0));
        if (!mouse) {
            return DescribeFailure(
                "Could not install the Win32 mouse hook on this desktop.", GetLastError());
        }
    }
    session.SetReady();

    // Poll stop while idle, and between messages if the input stream stays busy.
    while (!session.IsStopping()) {
        const DWORD result = MsgWaitForMultipleObjectsEx(
            0, nullptr, kStopIntervalMs, QS_ALLINPUT, MWMO_INPUTAVAILABLE);
        if (result == WAIT_FAILED) {
            return DescribeFailure("The Win32 hook message pump failed.", GetLastError());
        }
        while (!session.IsStopping() && PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE)) {
            if (message.message == WM_QUIT) {
                return {ErrorCode::BACKEND_DISCONNECTED, "The Win32 input message pump ended."};
            }
            DispatchMessageW(&message);
        }
    }
    return kStopped;
}

}  // namespace XOS::Hooker::Detail
