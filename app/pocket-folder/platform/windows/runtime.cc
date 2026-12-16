/**
 * @file runtime.cc
 * @brief Own a per-profile kernel event, notification icon and UI-thread context menu.
 */

#ifndef NOMINMAX
#define NOMINMAX
#endif

#include "../runtime.h"
#include "../indicator.h"
#include "../../biz/settings/files.h"

#include <utility>
#include <windows.h>
#include <shellapi.h>

namespace XOS::PocketFolder::Platform {

namespace {

/**
 * @brief Private shell callback delivered to the hidden message owner.
 */
constexpr UINT kNotify = WM_APP + 73;

/**
 * @brief Separate application profiles and Windows sessions without exposing path separators.
 * @param profile Absolute application data directory.
 * @return Stable object name shared only by instances using this profile.
 */
std::wstring Channel(const std::filesystem::path& profile) {
    std::uint64_t hash      = 14695981039346656037ULL;
    const auto    canonical = profile.lexically_normal();
    for (auto c : canonical.native()) {
        hash = (hash ^ static_cast<std::uint16_t>(c)) * 1099511628211ULL;
    }
    return L"PocketFolder." + std::to_wstring(hash);
}

/**
 * @brief Build a top-down premultiplied BGRA icon. The caller owns the returned HICON.
 * @param frame Cached animation index.
 * @return Native icon or null on graphics allocation failure.
 */
HICON Icon(unsigned frame) {
    BITMAPINFO info{};
    info.bmiHeader.biSize     = sizeof(BITMAPINFOHEADER);
    info.bmiHeader.biWidth    = kSide;
    info.bmiHeader.biHeight   = -kSide;
    info.bmiHeader.biPlanes   = 1;
    info.bmiHeader.biBitCount = 32;
    void* bits                = nullptr;
    auto  bitmap              = CreateDIBSection(nullptr, &info, DIB_RGB_COLORS, &bits, nullptr, 0);
    if (!bitmap) {
        return nullptr;
    }
    const auto& source = Indicator(frame);
    auto*       output = static_cast<std::uint8_t*>(bits);
    for (std::size_t i = 0; i < source.size(); i += 4) {
        const auto alpha = source[i + 3];
        for (std::size_t c = 0; c < 3; ++c) {
            output[i + c] = static_cast<std::uint8_t>((source[i + 2 - c] * alpha + 127) / 255);
        }
        output[i + 3] = alpha;
    }
    constexpr std::array<unsigned char, ((kSide + 15) / 16) * 2 * kSide> empty{};
    auto     mask = CreateBitmap(kSide, kSide, 1, 1, empty.data());
    ICONINFO description{TRUE, 0, 0, mask, bitmap};
    auto     result = mask ? CreateIconIndirect(&description) : nullptr;
    if (mask) {
        DeleteObject(mask);
    }
    DeleteObject(bitmap);
    return result;
}
}  // namespace

/**
 * @brief Lifetime-bound Win32 resources. Only the primary process creates the tray window.
 */
struct Runtime::Native {
    /**
     * @brief Single-instance event and a hidden top-level window receiving shell messages.
     */
    HANDLE       wake_   = nullptr;
    HWND         window_ = nullptr;
    std::wstring name_;
    UINT         restarted_ = 0;

    /**
     * @brief Cached graphics, current shell registration and selected menu command.
     */
    std::array<HICON, kFrames> icons_{};
    NOTIFYICONDATAW            item_{};
    bool                       visible_ = false;
    std::vector<Command>       commands_;
    Command                    pending_;

    /**
     * @brief Delete shell resources before letting another instance take ownership.
     */
    ~Native() {
        if (visible_) {
            Shell_NotifyIconW(NIM_DELETE, &item_);
        }
        if (window_) {
            DestroyWindow(window_);
        }
        for (auto icon : icons_) {
            if (icon) {
                DestroyIcon(icon);
            }
        }
        if (wake_) {
            CloseHandle(wake_);
        }
    }

    /**
     * @brief Refresh the icon in place, including after Explorer restarts.
     * @param frame Animation index.
     * @return True when the system accepted the registration or update.
     */
    bool Update(unsigned frame) {
        if (!window_) {
            return false;
        }
        auto& icon = icons_[frame % kFrames];
        if (!icon) {
            icon = Icon(frame);
        }
        if (!icon) {
            return visible_;
        }
        if (visible_ && item_.hIcon == icon) {
            return true;
        }
        item_.hIcon = icon;
        if (visible_) {
            if (Shell_NotifyIconW(NIM_MODIFY, &item_)) {
                return true;
            }
            visible_ = false;
        }
        visible_ = Shell_NotifyIconW(NIM_ADD, &item_) != FALSE;
        return visible_;
    }

    /**
     * @brief Keep commands bound to what was actually displayed during the menu loop.
     */
    void Menu() {
        const auto entries = commands_;
        auto       menu    = CreatePopupMenu();
        if (!menu) {
            return;
        }
        for (std::size_t i = 0; i < entries.size(); ++i) {
            if (entries[i].action_ == Action::EXIT) {
                AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
            }
            const auto   text = HostPath(entries[i].title_).wstring();
            std::wstring label;
            for (auto c : text) {
                if (c == L'&') {
                    label.push_back(c);
                }
                label.push_back(c);
            }
            AppendMenuW(menu, MF_STRING, i + 1, label.c_str());
        }
        POINT position{};
        GetCursorPos(&position);
        SetForegroundWindow(window_);
        const auto selected = TrackPopupMenuEx(
            menu,
            TPM_RETURNCMD | TPM_RIGHTBUTTON | TPM_NONOTIFY,
            position.x,
            position.y,
            window_,
            nullptr);
        PostMessageW(window_, WM_NULL, 0, 0);
        DestroyMenu(menu);
        if (selected > 0 && static_cast<std::size_t>(selected) <= entries.size()) {
            pending_ = entries[selected - 1];
        }
    }

    /**
     * @brief Receive shell and taskbar restart notifications.
     * @param handle Hidden owner.
     * @param message Native event identifier.
     * @param wparam Message-specific argument.
     * @param lparam Message-specific argument.
     * @return Native result.
     */
    static LRESULT CALLBACK Dispatch(HWND handle, UINT message, WPARAM wparam, LPARAM lparam) {
        if (message == WM_NCCREATE) {
            const auto* create = reinterpret_cast<const CREATESTRUCTW*>(lparam);
            SetWindowLongPtrW(
                handle, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(create->lpCreateParams));
        }
        auto* self = reinterpret_cast<Native*>(GetWindowLongPtrW(handle, GWLP_USERDATA));
        if (self && message == kNotify) {
            if (lparam == WM_RBUTTONUP || lparam == WM_LBUTTONUP || lparam == WM_CONTEXTMENU) {
                self->Menu();
            }
            return 0;
        }
        if (self && self->restarted_ && message == self->restarted_) {
            self->visible_ = false;
            (void)self->Update(0);
            return 0;
        }
        if (message == WM_CLOSE) {
            return 0;
        }
        return DefWindowProcW(handle, message, wparam, lparam);
    }

    /**
     * @brief Create a non-taskbar, non-visible receiver for the shell icon.
     * @return True on success.
     */
    bool Create() {
        WNDCLASSW cls{};
        cls.hInstance     = GetModuleHandleW(nullptr);
        cls.lpfnWndProc   = Dispatch;
        cls.lpszClassName = L"PocketFolder.Notification";
        if (!RegisterClassW(&cls) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS) {
            return false;
        }
        restarted_ = RegisterWindowMessageW(L"TaskbarCreated");
        window_    = CreateWindowExW(
            WS_EX_TOOLWINDOW,
            cls.lpszClassName,
            name_.c_str(),
            WS_POPUP,
            0,
            0,
            0,
            0,
            nullptr,
            nullptr,
            cls.hInstance,
            this);
        if (!window_) {
            return false;
        }
        item_.cbSize           = sizeof(item_);
        item_.hWnd             = window_;
        item_.uID              = 1;
        item_.uFlags           = NIF_ICON | NIF_MESSAGE | NIF_TIP;
        item_.uCallbackMessage = kNotify;
        wcscpy_s(item_.szTip, 128, L"PocketFolder");
        return true;
    }
};

/**
 * @brief Allocate inactive notification state.
 */
Runtime::Runtime() : native_(std::make_unique<Native>()) {
}

/**
 * @brief Release the native session after the last application window.
 */
Runtime::~Runtime() = default;

/**
 * @brief Atomically elect one owner using a kernel auto-reset event.
 * @param profile Per-user application data directory.
 * @return PRIMARY for the creator or NOTIFIED after a successful wake.
 */
Admission Runtime::Acquire(const std::filesystem::path& profile) {
    auto& state = *native_;
    if (!profile.is_absolute() || state.wake_) {
        return Admission::FAILED;
    }
    state.name_     = Channel(profile);
    const auto name = L"Local\\" + state.name_;
    SetLastError(ERROR_SUCCESS);
    HANDLE event = CreateEventW(nullptr, FALSE, FALSE, name.c_str());
    if (!event) {
        return Admission::FAILED;
    }
    if (GetLastError() == ERROR_ALREADY_EXISTS) {
        const auto receiver = FindWindowW(L"PocketFolder.Notification", state.name_.c_str());
        DWORD      pid      = 0;
        if (receiver && GetWindowThreadProcessId(receiver, &pid) && pid) {
            AllowSetForegroundWindow(pid);
        }
        const bool signaled = SetEvent(event) != FALSE;
        CloseHandle(event);
        return signaled ? Admission::NOTIFIED : Admission::FAILED;
    }
    state.wake_ = event;
    return Admission::PRIMARY;
}

/**
 * @brief Install the menu and cache its exact target paths.
 * @param items Localized commands.
 * @return True while a tray icon is present.
 */
bool Runtime::Publish(const std::vector<Command>& items) {
    auto& state = *native_;
    if (!state.wake_ || (!state.window_ && !state.Create())) {
        return false;
    }
    if (state.commands_ != items) {
        state.commands_ = items;
    }
    return state.visible_ || state.Update(0);
}

/**
 * @brief Advance the animated drive and deliver at most one pending command.
 * @param frame Indicator frame.
 * @return Selected command or NONE.
 */
Command Runtime::Tick(unsigned frame) {
    auto& state = *native_;
    (void)state.Update(frame);
    if (state.wake_ && WaitForSingleObject(state.wake_, 0) == WAIT_OBJECT_0) {
        return {Action::SHOW};
    }
    return std::exchange(state.pending_, Command{});
}

/**
 * @brief Restore a hidden or minimized owner without unmaximizing it.
 * @param window Main or active modal window.
 */
void Raise(UI::Window& window) {
    (void)window.PerformFrameAction(UI::WindowFrameAction::ACTIVATE);
}

/**
 * @brief Hide the main window while its tray and services stay alive.
 * @param window Main owner.
 * @return True after the window is hidden.
 */
bool HideToTray(UI::Window& window) {
    return window.PerformFrameAction(UI::WindowFrameAction::HIDE);
}

}  // namespace XOS::PocketFolder::Platform
