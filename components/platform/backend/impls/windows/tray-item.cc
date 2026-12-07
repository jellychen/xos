/**
 * @file tray-item.cc
 * @brief Publishes Windows notification-area items behind a hidden message window.
 */

#include "../../desktop-internal.h"

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <shellapi.h>

#include <algorithm>
#include <atomic>
#include <future>
#include <limits>
#include <thread>

namespace XOS::Platform::Internal {
namespace {

/**
 * @brief Converts a registered tray label to UTF-16 for Shell APIs.
 * @param text UTF-8 text without embedded null bytes.
 * @return Converted text, or no value for invalid UTF-8.
 */
std::optional<std::wstring> WindowsTrayText(std::string_view text) {
    if (text.empty()) {
        return std::wstring{};
    }
    if (text.size() > std::numeric_limits<int>::max()) {
        return std::nullopt;
    }
    const int  count = static_cast<int>(text.size());
    const auto length =
        MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text.data(), count, nullptr, 0);
    if (!length) {
        return std::nullopt;
    }
    std::wstring wide(length, L'\0');
    if (!MultiByteToWideChar(
            CP_UTF8, MB_ERR_INVALID_CHARS, text.data(), count, wide.data(), length)) {
        return std::nullopt;
    }
    return wide;
}

/**
 * @brief Owns the window, Shell notification icon and native menu for one tray item.
 */
class WindowsTrayRegistration final {
public:

    /**
     * @brief Starts a Windows tray notification window and waits for publication.
     * @param options Icon, tooltip and actions.
     * @param signal Worker wake callback.
     * @return The owning registration or the Windows initialization error.
     */
    static Result<std::shared_ptr<void>> Start(
        const TrayItemOptions& options,
        TrayCallback           signal) {
        auto watch        = std::make_shared<WindowsTrayRegistration>();
        watch->signal_    = std::move(signal);
        watch->icon_path_ = options.icon_;
        auto tooltip      = WindowsTrayText(options.tooltip_);
        if (!tooltip) {
            return Error{ErrorCode::INVALID_ARGUMENT, "Tray tooltip must be valid UTF-8"};
        }
        watch->tooltip_ = std::move(*tooltip);
        for (const auto& item : options.menu_) {
            auto label = WindowsTrayText(item.label_);
            if (!label) {
                return Error{ErrorCode::INVALID_ARGUMENT, "Tray labels must be valid UTF-8"};
            }
            watch->menu_.emplace_back(std::move(*label), item);
        }
        std::promise<ActionResult> started;
        auto                       ready = started.get_future();
        watch->thread_ =
            std::thread([instance = watch.get(), started = std::move(started)]() mutable {
                instance->Run(started);
            });
        if (auto result = ready.get(); std::holds_alternative<Error>(result)) {
            return std::get<Error>(std::move(result));
        }
        return std::shared_ptr<void>(std::move(watch));
    }

    /**
     * @brief Interrupts menu tracking and waits for notification icon cleanup.
     */
    ~WindowsTrayRegistration() {
        if (thread_.joinable()) {
            if (const auto window = window_.load()) {
                PostMessageW(window, WM_CLOSE, 0, 0);
            }
            thread_.join();
        }
    }

private:

    // The window class is shared in this process. This message is reserved for Shell callbacks.
    static constexpr wchar_t class_name_[] = L"NXR.Platform.StatusTray";
    static constexpr UINT    tray_message_ = WM_APP + 50;

    // The window owns one retry timer, with both delays in milliseconds.
    static constexpr UINT_PTR retry_timer_         = 1;
    static constexpr UINT     initial_retry_delay_ = 250;
    static constexpr UINT     maximum_retry_delay_ = 4000;

    /**
     * @brief Routes Shell callbacks to the registration owning this window.
     * @param window Private notification window.
     * @param message Windows message identifier.
     * @param word Message-specific word.
     * @param parameter Message-specific parameter.
     * @return The Windows message result.
     */
    static LRESULT CALLBACK
    WindowProcedure(HWND window, UINT message, WPARAM word, LPARAM parameter) {
        if (message == WM_NCCREATE) {
            const auto* info = reinterpret_cast<const CREATESTRUCTW*>(parameter);
            SetWindowLongPtrW(
                window, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(info->lpCreateParams));
        }
        auto* item =
            reinterpret_cast<WindowsTrayRegistration*>(GetWindowLongPtrW(window, GWLP_USERDATA));
        if (!item) {
            return DefWindowProcW(window, message, word, parameter);
        }
        if (message == WM_CLOSE) {
            item->StopRetry(window);
            EndMenu();
            PostQuitMessage(0);
            return 0;
        }
        if (message == item->taskbar_created_ && message != 0 && item->data_.hWnd) {
            item->Republish(window);
            return 0;
        }
        if (message == WM_TIMER && word == retry_timer_) {
            // A timer message queued before cancellation may still reach the window.
            if (item->retry_pending_) {
                item->Republish(window);
            }
            return 0;
        }
        if (message != tray_message_) {
            return DefWindowProcW(window, message, word, parameter);
        }
        switch (LOWORD(parameter)) {
        case WM_RBUTTONUP:
        case WM_CONTEXTMENU: item->ShowMenu(window); break;
        case WM_LBUTTONUP:
        case NIN_SELECT:
        case NIN_KEYSELECT:  item->signal_({TrayEventKind::ACTIVATED, std::nullopt}); break;
        default:             break;
        }
        return 0;
    }

    /**
     * @brief Recreates the icon when Explorer replaces its notification area.
     * @return Whether the Shell accepted the notification icon.
     */
    bool Publish() {
        // TaskbarCreated can also accompany a DPI change while the icon is still registered.
        if (!Shell_NotifyIconW(NIM_ADD, &data_) && !Shell_NotifyIconW(NIM_MODIFY, &data_)) {
            return false;
        }
        data_.uVersion = NOTIFYICON_VERSION_4;
        Shell_NotifyIconW(NIM_SETVERSION, &data_);
        return true;
    }

    /**
     * @brief Restores the icon immediately or backs off while Explorer is unavailable.
     * @param window Owner of the retry timer and notification icon.
     */
    void Republish(HWND window) {
        if (Publish()) {
            StopRetry(window);
            return;
        }
        // Reset the window's existing timer so each failure increases the retry delay.
        if (SetTimer(window, retry_timer_, retry_delay_, nullptr)) {
            retry_pending_ = true;
            retry_delay_   = std::min(retry_delay_ * 2, maximum_retry_delay_);
        }
    }

    /**
     * @brief Disarms pending publication and resets the delay for a later Explorer restart.
     * @param window Owner of the retry timer.
     */
    void StopRetry(HWND window) {
        if (retry_pending_) {
            KillTimer(window, retry_timer_);
            retry_pending_ = false;
        }
        retry_delay_ = initial_retry_delay_;
    }

    /**
     * @brief Presents the system menu and forwards the selected application action.
     * @param window Owner of the native menu.
     */
    void ShowMenu(HWND window) {
        if (!native_menu_) {
            return;
        }
        POINT pointer{};
        if (!GetCursorPos(&pointer)) {
            return;
        }
        SetForegroundWindow(window);
        const auto command = TrackPopupMenu(
            native_menu_,
            TPM_RETURNCMD | TPM_NONOTIFY | TPM_RIGHTBUTTON,
            pointer.x,
            pointer.y,
            0,
            window,
            nullptr);
        PostMessageW(window, WM_NULL, 0, 0);
        if (command > 0 && static_cast<std::size_t>(command) <= menu_.size()) {
            signal_({TrayEventKind::MENU_ACTION, menu_[command - 1].second.id_});
        }
    }

    /**
     * @brief Creates a popup menu using compact Windows command IDs.
     * @return True when all menu items were added.
     */
    bool PrepareMenu() {
        if (menu_.empty()) {
            return true;
        }
        native_menu_ = CreatePopupMenu();
        if (!native_menu_) {
            return false;
        }
        for (std::size_t i = 0; i < menu_.size(); ++i) {
            const auto& [label, action] = menu_[i];
            if (!AppendMenuW(
                    native_menu_,
                    MF_STRING | (action.enabled_ ? MF_ENABLED : MF_GRAYED),
                    i + 1,
                    label.c_str())) {
                return false;
            }
        }
        return true;
    }

    /**
     * @brief Creates the hidden window, publishes the icon, and pumps Shell events.
     * @param started Receives the explicit publication result.
     */
    void Run(std::promise<ActionResult>& started) {
        const auto instance = GetModuleHandleW(nullptr);
        WNDCLASSW  settings{};
        settings.lpfnWndProc   = WindowProcedure;
        settings.hInstance     = instance;
        settings.lpszClassName = class_name_;
        HWND window            = nullptr;
        if (RegisterClassW(&settings) || GetLastError() == ERROR_CLASS_ALREADY_EXISTS) {
            window = CreateWindowExW(
                WS_EX_TOOLWINDOW,
                class_name_,
                L"",
                WS_POPUP,
                0,
                0,
                0,
                0,
                nullptr,
                nullptr,
                instance,
                this);
        }
        taskbar_created_       = RegisterWindowMessageW(L"TaskbarCreated");
        const auto icon        = icon_path_.empty() ? LoadIconW(nullptr, MAKEINTRESOURCEW(32512))
                                                    : static_cast<HICON>(LoadImageW(
                                                   nullptr,
                                                   icon_path_.c_str(),
                                                   IMAGE_ICON,
                                                   0,
                                                   0,
                                                   LR_LOADFROMFILE | LR_DEFAULTSIZE));
        data_.cbSize           = sizeof(data_);
        data_.hWnd             = window;
        data_.uID              = 1;
        data_.uFlags           = NIF_ICON | NIF_MESSAGE | NIF_TIP | NIF_SHOWTIP;
        data_.hIcon            = icon;
        data_.uCallbackMessage = tray_message_;
        auto size              = std::min(tooltip_.size(), std::size(data_.szTip) - 1);
        if (size && tooltip_[size - 1] >= 0xd800 && tooltip_[size - 1] <= 0xdbff) {
            --size;
        }
        std::copy_n(tooltip_.data(), size, data_.szTip);
        if (window && icon && PrepareMenu() && Publish()) {
            window_.store(window);
            started.set_value(std::monostate{});
            MSG message{};
            while (GetMessageW(&message, nullptr, 0, 0) > 0) {
                TranslateMessage(&message);
                DispatchMessageW(&message);
            }
            window_.store(nullptr);
            StopRetry(window);
            Shell_NotifyIconW(NIM_DELETE, &data_);
        } else {
            started.set_value(
                Error{ErrorCode::UNAVAILABLE, "Windows could not publish the tray item"});
        }
        if (native_menu_) {
            DestroyMenu(native_menu_);
        }
        if (icon && !icon_path_.empty()) {
            DestroyIcon(icon);
        }
        if (window) {
            DestroyWindow(window);
        }
    }

    // The immutable copied options outlive the Shell message loop.
    TrayCallback                                       signal_;
    std::filesystem::path                              icon_path_;
    std::wstring                                       tooltip_;
    std::vector<std::pair<std::wstring, TrayMenuItem>> menu_;
    // The native resources are created and destroyed by the message thread.
    NOTIFYICONDATAW   data_{};
    HMENU             native_menu_     = nullptr;
    UINT              taskbar_created_ = 0;
    UINT              retry_delay_     = initial_retry_delay_;
    bool              retry_pending_   = false;
    std::atomic<HWND> window_{nullptr};
    std::thread       thread_;
};

}  // namespace

/**
 * @brief Looks up the Explorer taskbar window in the current Windows desktop session.
 * @return Available when the Windows shell exposes a notification area.
 */
Availability QueryNativeTray() {
    return FindWindowW(L"Shell_TrayWnd", nullptr) ? Availability::AVAILABLE
                                                  : Availability::UNAVAILABLE;
}

/**
 * @brief Publishes a Windows notification area item on its native message thread.
 * @param options Icon, tooltip and menu actions to publish.
 * @param signal Receives interactions from the shell registration.
 * @return An owning item registration or an error when startup fails.
 */
Result<std::shared_ptr<void>> AddNativeTrayItem(
    const TrayItemOptions& options,
    TrayCallback           signal) {
    return WindowsTrayRegistration::Start(options, std::move(signal));
}

}  // namespace XOS::Platform::Internal
