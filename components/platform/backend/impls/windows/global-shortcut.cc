/**
 * @file global-shortcut.cc
 * @brief Registers Windows hot keys on a message thread without a visible window.
 */

#include "../../desktop-internal.h"

#include <windows.h>

#include <atomic>
#include <future>
#include <thread>

namespace XOS::Platform::Internal {
namespace {

/**
 * @brief Maps a portable key to the matching Windows virtual key.
 * @param key Shortcut key to translate.
 * @return The Windows virtual key.
 */
UINT WindowsVirtualKey(ShortcutKey key) {
    if (key <= ShortcutKey::Z) {
        return 'A' + static_cast<UINT>(key);
    }
    if (key <= ShortcutKey::DIGIT_9) {
        return '0' + static_cast<UINT>(key) - static_cast<UINT>(ShortcutKey::DIGIT_0);
    }
    if (key <= ShortcutKey::F12) {
        return VK_F1 + static_cast<UINT>(key) - static_cast<UINT>(ShortcutKey::F1);
    }
    switch (key) {
    case ShortcutKey::SPACE:      return VK_SPACE;
    case ShortcutKey::ENTER:      return VK_RETURN;
    case ShortcutKey::TAB:        return VK_TAB;
    case ShortcutKey::ESCAPE:     return VK_ESCAPE;
    case ShortcutKey::BACKSPACE:  return VK_BACK;
    case ShortcutKey::DELETE_KEY: return VK_DELETE;
    case ShortcutKey::LEFT:       return VK_LEFT;
    case ShortcutKey::RIGHT:      return VK_RIGHT;
    case ShortcutKey::UP:         return VK_UP;
    case ShortcutKey::DOWN:       return VK_DOWN;
    case ShortcutKey::HOME:       return VK_HOME;
    case ShortcutKey::END:        return VK_END;
    case ShortcutKey::PAGE_UP:    return VK_PRIOR;
    case ShortcutKey::PAGE_DOWN:  return VK_NEXT;
    default:                      return 0;
    }
}

/**
 * @brief Owns a thread-local RegisterHotKey registration and its message queue.
 */
class WindowsShortcutRegistration final {
public:

    /**
     * @brief Starts the message thread and waits for the registration result.
     * @param shortcut Key combination to register.
     * @param signal Worker callback.
     * @return Owning registration or the underlying Windows error.
     */
    static Result<std::shared_ptr<void>> Start(GlobalShortcut shortcut, ShortcutCallback signal) {
        auto                watch = std::make_shared<WindowsShortcutRegistration>();
        std::promise<DWORD> confirmation;
        auto                ready = confirmation.get_future();
        watch->thread_            = std::thread([instance = watch.get(),
                                      shortcut,
                                      signal       = std::move(signal),
                                      confirmation = std::move(confirmation)]() mutable {
            instance->Run(shortcut, signal, confirmation);
        });
        const auto status         = ready.get();
        if (status != ERROR_SUCCESS) {
            return Error{
                status == ERROR_HOTKEY_ALREADY_REGISTERED ? ErrorCode::CONFLICT
                                                          : ErrorCode::UNAVAILABLE,
                std::system_category().message(static_cast<int>(status))};
        }
        return std::shared_ptr<void>(std::move(watch));
    }

    /**
     * @brief Interrupts the message queue and waits for native cleanup.
     */
    ~WindowsShortcutRegistration() {
        if (thread_.joinable()) {
            if (const auto id = thread_id_.load()) {
                PostThreadMessageW(id, WM_QUIT, 0, 0);
            }
            thread_.join();
        }
    }

private:

    /**
     * @brief Owns and drains the Windows message queue until cancellation.
     * @param shortcut Combination passed to RegisterHotKey.
     * @param signal Worker callback.
     * @param ready Promise fulfilled once registration succeeds or fails.
     */
    void Run(GlobalShortcut shortcut, const ShortcutCallback& signal, std::promise<DWORD>& ready) {
        constexpr int kShortcutId = 1;
        UINT          modifiers   = MOD_NOREPEAT;
        if (HasModifier(shortcut.modifiers_, ShortcutModifier::SHIFT)) {
            modifiers |= MOD_SHIFT;
        }
        if (HasModifier(shortcut.modifiers_, ShortcutModifier::CONTROL)) {
            modifiers |= MOD_CONTROL;
        }
        if (HasModifier(shortcut.modifiers_, ShortcutModifier::ALT)) {
            modifiers |= MOD_ALT;
        }
        if (HasModifier(shortcut.modifiers_, ShortcutModifier::META)) {
            modifiers |= MOD_WIN;
        }
        MSG message{};
        PeekMessageW(&message, nullptr, 0, 0, PM_NOREMOVE);
        if (!RegisterHotKey(nullptr, kShortcutId, modifiers, WindowsVirtualKey(shortcut.key_))) {
            const auto failure = GetLastError();
            ready.set_value(failure ? failure : ERROR_NOT_SUPPORTED);
            return;
        }
        thread_id_.store(GetCurrentThreadId());
        ready.set_value(ERROR_SUCCESS);
        while (GetMessageW(&message, nullptr, 0, 0) > 0) {
            if (message.message == WM_HOTKEY && message.wParam == kShortcutId) {
                signal();
            }
        }
        UnregisterHotKey(nullptr, kShortcutId);
        thread_id_.store(0);
    }

    // The thread ID identifies the queue used to interrupt registration on destruction.
    std::atomic<DWORD> thread_id_ = 0;
    std::thread        thread_;
};

}  // namespace

/**
 * @brief Checks whether the current system can register a global shortcut.
 * @return Availability of the service in the current session.
 */
Availability QueryNativeGlobalShortcut() {
    return Availability::AVAILABLE;
}

/**
 * @brief Creates a native registration that owns the exact requested shortcut.
 * @param shortcut Key and modifiers to register on the system desktop.
 * @param signal Callback that wakes the owning event worker.
 * @return An owning native registration or the Windows registration error.
 */
Result<std::shared_ptr<void>> RegisterNativeGlobalShortcut(
    GlobalShortcut   shortcut,
    ShortcutCallback signal) {
    return WindowsShortcutRegistration::Start(shortcut, std::move(signal));
}

}  // namespace XOS::Platform::Internal
