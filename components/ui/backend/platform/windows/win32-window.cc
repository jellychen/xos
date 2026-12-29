/**
 * @file win32-window.cc
 * @brief Implements Win32 window messages, DPI and GDI presentation.
 */

#include "win32-window.h"
#include "win32-accent-policy.h"

#include "win32-dpi.h"

#include "../../key-event.h"

#include "layered-surface.h"
#include "vertical-blank.h"
#include "win32-accessibility.h"
#include "win32-file-drop.h"
#include "win32-frame.h"
#include "win32-composition.h"
#include "win32-gpu-renderer.h"

#include "../../pointer-event.h"
#include "../../text-input-event.h"
#include "../../text-input-state.h"
#include "../../window-options.h"

#include "common/functional/scope-exit.h"

#include "include/core/SkColorSpace.h"
#include "include/core/SkPixmap.h"
#include "include/core/SkSurface.h"

#include <windowsx.h>
#include <dwmapi.h>
#include <imm.h>

#include <algorithm>
#include <climits>
#include <cmath>
#include <new>
#include <optional>
#include <string>
#include <utility>

namespace XOS::UI::Detail {
namespace {

/*
 * Win32 has no nonactivating equivalent of SW_MAXIMIZE. During this
 * synchronous show only, veto activation of the requested palette on its
 * own GUI thread. Other HWNDs and other threads keep their normal policy.
 */
thread_local HWND passiveShowWindow = nullptr;

/**
 * @brief Decide whether an auxiliary palette may take native activation.
 * @param code Code.
 * @param wParam W param.
 * @param lParam L param.
 * @return Native window procedure result for the activation message.
 */
LRESULT CALLBACK FilterPaletteActivation(int code, WPARAM wParam, LPARAM lParam) {
    if (code == HCBT_ACTIVATE && reinterpret_cast<HWND>(wParam) == passiveShowWindow) {
        return 1;
    }
    return CallNextHookEx(nullptr, code, wParam, lParam);
}

/**
 * @brief Present an auxiliary window without activating it.
 * @param window Native window associated with the operation.
 * @param command Command associated with this action.
 * @return True if the operation succeeds.
 */
bool ShowPassiveWindow(HWND window, int command) {
    if (command == SW_MINIMIZE) {
        command = SW_SHOWMINNOACTIVE;
    }
    if (command == SW_RESTORE) {
        command = SW_SHOWNOACTIVATE;
    }
    if (command != SW_MAXIMIZE) {
        ShowWindow(window, command);
        return true;
    }
    const auto hook =
        SetWindowsHookExW(WH_CBT, FilterPaletteActivation, nullptr, GetCurrentThreadId());
    if (!hook) {
        return false;
    }
    const auto             previous = std::exchange(passiveShowWindow, window);
    XOS::Common::ScopeExit cleanup([&]() noexcept {
        passiveShowWindow = previous;
        UnhookWindowsHookEx(hook);
    });
    ShowWindow(window, command);
    return IsZoomed(window) != FALSE;
}

/**
 * @brief Window class registered in the current Win32 module.
 */
constexpr wchar_t kWindowClass[] = L"NXR.DesktopWindow";

/**
 * @brief Keep buffers warm during brief minimize and restore gestures.
 */
constexpr UINT kMinimizeGraceMs = 1000;

/**
 * @brief Read standard Win32 system colors in opaque Skia format.
 * @param index Native system color identifier.
 * @return Opaque sRGB color.
 */
SkColor ReadSystemColor(int index) noexcept {
    const auto color = GetSysColor(index);
    return SkColorSetRGB(GetRValue(color), GetGValue(color), GetBValue(color));
}

/**
 * @brief Resolve the user's current Windows appearance preferences.
 * @param frameDark Optional window-specific tone. High contrast still uses system colors.
 * @return Desktop preferences for Skia controls and DWM chrome.
 */
WindowAppearance ReadWindowsAppearance(std::optional<bool> frameDark) noexcept {
    constexpr wchar_t kPersonalize[] =
        L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize";
    constexpr wchar_t kAppsUseLightTheme[] = L"AppsUseLightTheme";
    DWORD             light                = 1;
    DWORD             bytes                = sizeof(light);
    const bool        dark                 = frameDark ? *frameDark
                                                       : RegGetValueW(
                                      HKEY_CURRENT_USER,
                                      kPersonalize,
                                      kAppsUseLightTheme,
                                      RRF_RT_REG_DWORD,
                                      nullptr,
                                      &light,
                                      &bytes) == ERROR_SUCCESS &&
                                      light == 0;
    HIGHCONTRASTW     contrast{};
    contrast.cbSize = sizeof(contrast);
    const bool highContrast =
        SystemParametersInfoW(SPI_GETHIGHCONTRAST, sizeof(contrast), &contrast, 0) &&
        (contrast.dwFlags & HCF_HIGHCONTRASTON);
    DWORD            tint   = 0;
    BOOL             opaque = FALSE;
    const auto       accent = !highContrast && SUCCEEDED(DwmGetColorizationColor(&tint, &opaque))
                                  ? SkColorSetA(tint, 255)
                                  : ReadSystemColor(COLOR_HIGHLIGHT);
    const auto       background = ReadSystemColor(COLOR_WINDOW);
    WindowAppearance appearance;
    appearance.dark_ =
        highContrast
            ? SkColorGetR(background) + SkColorGetG(background) + SkColorGetB(background) < 3 * 128
            : dark;
    appearance.increased_contrast_   = highContrast;
    DWORD transparency               = 1;
    bytes                            = sizeof(transparency);
    appearance.reduced_transparency_ = RegGetValueW(
                                           HKEY_CURRENT_USER,
                                           kPersonalize,
                                           L"EnableTransparency",
                                           RRF_RT_REG_DWORD,
                                           nullptr,
                                           &transparency,
                                           &bytes) == ERROR_SUCCESS &&
                                       transparency == 0;
    appearance.accent_ = accent;
    if (!highContrast) {
        appearance.window_background_  = dark ? 0xFF202020 : ReadSystemColor(COLOR_3DFACE);
        appearance.content_background_ = dark ? 0xFF1B1B1B : background;
    }
    return appearance;
}

/**
 * @brief Apply the system material to the HWND and extend it into the Skia client area.
 * @param window Native window with its regular redirection and nonclient chrome.
 * @param backdrop Semantic backdrop requested for the client area.
 * @return True when the desktop accepted both settings.
 */
bool InstallBackdrop(HWND window, WindowBackdrop backdrop) noexcept {
    /*
     * Use the documented attribute values even when building with an SDK older than 22621.
     */
    constexpr DWORD kSystemBackdrop         = 38;
    constexpr DWORD kRedirectionBitmapAlpha = 39;
    constexpr DWORD kNone                   = 1;
    constexpr DWORD kMainWindow             = 2;
    constexpr DWORD kTransientWindow        = 3;
    constexpr DWORD kTabbedWindow           = 4;
    DWORD           material                = kMainWindow;
    if (backdrop == WindowBackdrop::TRANSIENT || backdrop == WindowBackdrop::GLASS) {
        material = kTransientWindow;
    } else if (backdrop == WindowBackdrop::SIDEBAR || backdrop == WindowBackdrop::TABBED) {
        material = kTabbedWindow;
    }
    if (FAILED(DwmSetWindowAttribute(window, kSystemBackdrop, &material, sizeof(material)))) {
        return false;
    }
    const MARGINS glass{-1, -1, -1, -1};
    if (SUCCEEDED(DwmExtendFrameIntoClientArea(window, &glass))) {
        /*
         * Windows 11 24H2 can explicitly opt the redirection bitmap into premultiplied alpha.
         */
        const BOOL alpha = TRUE;
        DwmSetWindowAttribute(window, kRedirectionBitmapAlpha, &alpha, sizeof(alpha));
        return true;
    }
    DwmSetWindowAttribute(window, kSystemBackdrop, &kNone, sizeof(kNone));
    return false;
}

/**
 * @brief Older Windows 10 builds have no DWMWA_SYSTEMBACKDROP_TYPE. This optional
 * accent policy is undocumented. Never require it for window creation.
 * @param window Native window associated with the operation.
 * @return True if the operation succeeds.
 */
bool TryLegacyGlass(HWND window) noexcept {
    /**
     * @brief Native attribute identifier and the byte range supplied to the Windows API.
     */
    struct Attribute {
        /**
         * @brief Stable identity used for lookup across updates.
         */
        int id_;

        /**
         * @brief Data used by the win32 window.
         */
        void* data_;

        /**
         * @brief Size of the attribute payload in bytes.
         */
        SIZE_T size_;
    };

    using SetAttribute = BOOL(WINAPI*)(HWND, Attribute*);
    const auto module  = GetModuleHandleW(L"user32.dll");
    if (!module) {
        return false;
    }
    const auto set =
        reinterpret_cast<SetAttribute>(GetProcAddress(module, "SetWindowCompositionAttribute"));
    if (!set) {
        return false;
    }
    constexpr int                 kBlurBehind   = 3;
    constexpr int                 kAccentPolicy = 19;
    XOS::UI::Detail::AccentPolicy policy{kBlurBehind, 0, 0, 0};
    Attribute                     attr{kAccentPolicy, &policy, sizeof(policy)};
    return set(window, &attr) != FALSE;
}

/**
 * @brief Read the client-area animation preference from Windows accessibility settings.
 * @return True when the setting was read and animations are disabled.
 */
bool PrefersReducedMotion() noexcept {
    BOOL enabled = TRUE;
    return SystemParametersInfoW(SPI_GETCLIENTAREAANIMATION, 0, &enabled, 0) && !enabled;
}

/**
 * @brief Convert a portable title for the Unicode window APIs.
 * @param text Borrowed UTF-8 text.
 * @return UTF-16 title or an empty string for invalid input.
 */
std::wstring ToWide(std::string_view text) {
    if (text.empty() || text.size() > static_cast<std::size_t>(INT_MAX)) {
        return {};
    }
    const auto size = static_cast<int>(text.size());
    const auto length =
        MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text.data(), size, nullptr, 0);
    std::wstring result(length, L'\0');
    if (length > 0) {
        MultiByteToWideChar(
            CP_UTF8, MB_ERR_INVALID_CHARS, text.data(), size, result.data(), length);
    }
    return result;
}

/**
 * @brief Translate Win32 virtual keys to portable editor actions.
 * @param key Win32 virtual key.
 * @param editor True when printable text is directed to an editor.
 * @param shift True while the native Shift modifier is held.
 * @return Portable command if the virtual key is used for editing or focus.
 */
std::optional<TextCommand> GetCommand(WPARAM key, bool editor, bool shift) {
    /*
     * AltGr can report both Ctrl and Alt while producing a printable character.
     */
    const bool control =
        (GetKeyState(VK_CONTROL) & 0x8000) != 0 && (GetKeyState(VK_MENU) & 0x8000) == 0;
    const bool word = control && editor;
    if (control) {
        if (key == 'C' || key == VK_INSERT) {
            return TextCommand::COPY;
        }
        if (key == 'X') {
            return TextCommand::CUT;
        }
        if (key == 'V') {
            return TextCommand::PASTE;
        }
        if (key == 'A') {
            return TextCommand::SELECT_ALL;
        }
        if (key == 'Z') {
            return shift ? TextCommand::REDO : TextCommand::UNDO;
        }
        if (key == 'Y') {
            return TextCommand::REDO;
        }
    }
    if (shift) {
        if (key == VK_INSERT) {
            return TextCommand::PASTE;
        }
        if (key == VK_DELETE && !word) {
            return TextCommand::CUT;
        }
    }
    switch (key) {
    case VK_LEFT:   return word ? TextCommand::PREVIOUS_WORD_START : TextCommand::LEFT;
    case VK_RIGHT:  return word ? TextCommand::NEXT_WORD_START : TextCommand::RIGHT;
    case VK_UP:     return TextCommand::UP;
    case VK_DOWN:   return TextCommand::DOWN;
    case VK_HOME:   return TextCommand::HOME;
    case VK_END:    return TextCommand::END;
    case VK_BACK:   return word ? TextCommand::DELETE_WORD_BACKWARD : TextCommand::BACKSPACE;
    case VK_DELETE: return word ? TextCommand::DELETE_WORD_FORWARD : TextCommand::DELETE_FORWARD;
    case VK_RETURN: return TextCommand::ENTER;
    case VK_TAB:    return TextCommand::TAB;
    case VK_ESCAPE: return TextCommand::ESCAPE;
    case VK_SPACE:  return editor ? std::nullopt : std::optional(TextCommand::ACTIVATE);
    }
    return {};
}

/**
 * @brief Read a UTF-16 string from the native IME editing context.
 * @param context Borrowed Windows input context.
 * @param kind Native composition or result string selector.
 * @return Owned text, or no value when IMM cannot provide a complete UTF-16 read.
 */
std::optional<std::u16string> GetImeString(HIMC context, DWORD kind) {
    const auto size = ImmGetCompositionStringW(context, kind, nullptr, 0);
    if (size < 0 || size % sizeof(char16_t) != 0) {
        return std::nullopt;
    }
    if (size == 0) {
        return std::u16string{};
    }
    std::u16string value(size / sizeof(char16_t), u'\0');
    const auto     copied = ImmGetCompositionStringW(context, kind, value.data(), size);
    if (copied < 0 || copied > size || copied % sizeof(char16_t) != 0) {
        return std::nullopt;
    }
    value.resize(static_cast<std::size_t>(copied) / sizeof(char16_t));
    return value;
}

/**
 * @brief Select the first hardware candidate that can host the configured Nerion package.
 * @param options Window's requested drawing mode and optional GPU restriction.
 * @return Initial GPU fallback cursor, or NONE for software drawing.
 */
Win32GpuBackend InitialGpuBackend(const WindowOptions& options) noexcept {
    if (options.render_mode_ != RenderMode::GPU) {
        return Win32GpuBackend::NONE;
    }
    if (options.win32_gpu_) {
        return *options.win32_gpu_;
    }
#if defined(NXR_UI_D3D12_ONLY)
    return Win32GpuBackend::D3D;
#else
    return Win32GpuBackend::ANGLE_VULKAN;
#endif
}

}

/**
 * @brief Create the native window and stage its first desktop presentation.
 * @param options Initial window properties.
 * @param auxiliary Use alpha for a popup or dialog without adding a system caption.
 * @param frameAlpha True when only the client frame requires alpha coverage.
 */
Win32Window::Win32Window(const WindowOptions& options, bool auxiliary, bool frameAlpha)
    : Window(options, auxiliary),
      borderless_(options.borderless_ || options.layered_),
      frame_dark_(options.frame_dark_),
      layered_(options.layered_ || auxiliary),
      next_gpu_backend_(InitialGpuBackend(options)),
      resizable_(options.resizable_),
      draggable_window_(options.draggable_),
      min_size_{options.min_width_, options.min_height_},
      max_size_{options.max_width_, options.max_height_} {
    const bool useGpu = next_gpu_backend_ != Win32GpuBackend::NONE;
    wheel_settings_.Refresh();
    SetNativeKeyboardFocus(false);
    SetNativeCursor(GetCursor());
    const auto instance = GetModuleHandleW(nullptr);
    WNDCLASSW  windowClass{};
    windowClass.style         = CS_DBLCLKS;
    windowClass.lpfnWndProc   = HandleMessage;
    windowClass.hInstance     = instance;
    windowClass.hCursor       = LoadCursorW(nullptr, MAKEINTRESOURCEW(32512));
    windowClass.lpszClassName = kWindowClass;
    if (!RegisterClassW(&windowClass) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS) {
        return;
    }

    DWORD style = borderless_ ? WS_POPUP | WS_SYSMENU : WS_OVERLAPPEDWINDOW;
    style |= WS_CLIPCHILDREN;
    if (options.custom_title_bar_) {
        style |= WS_MINIMIZEBOX | WS_MAXIMIZEBOX;
    }
    if (borderless_ && resizable_) {
        style |= WS_THICKFRAME;
    }
    if (!resizable_) {
        style &= ~WS_THICKFRAME;
    }
    if (!AllowsFrameAction(WindowFrameAction::MINIMIZE)) {
        style &= ~WS_MINIMIZEBOX;
    }
    if (!AllowsFrameAction(WindowFrameAction::MAXIMIZE)) {
        style &= ~WS_MAXIMIZEBOX;
    }
    if (!options.closable_ && !(style & (WS_MINIMIZEBOX | WS_MAXIMIZEBOX))) {
        style &= ~WS_SYSMENU;
    }
    const auto owner = std::dynamic_pointer_cast<Win32Window>(options.owner_);

    /*
     * Give the shell the final role on creation, even for keyboard-active
     * dialogs. WS_EX_NOACTIVATE remains a separate focus policy.
     */
    DWORD extended = GetRole() == WindowRole::TOOL ? WS_EX_TOOLWINDOW
                     : borderless_ && !owner       ? WS_EX_APPWINDOW
                                                   : 0;
    if (layered_) {
        extended |= (useGpu || options.render_mode_ == RenderMode::EXTERNAL)
                        ? WS_EX_NOREDIRECTIONBITMAP
                        : WS_EX_LAYERED;
    }
    if (options.always_on_top_) {
        extended |= WS_EX_TOPMOST;
    }
    if (!IsFocusable()) {
        extended |= WS_EX_NOACTIVATE;
    }
    const UINT dpi = owner ? owner->LayoutDpi() : GetDpiForSystem();
    RECT       size{0, 0, MulDiv(options.width_, dpi, 96), MulDiv(options.height_, dpi, 96)};
    if (!borderless_) {
        AdjustWindowRectExForDpi(&size, style, FALSE, extended, dpi);
    }
    auto width  = size.right - size.left;
    auto height = size.bottom - size.top;
    int  x      = CW_USEDEFAULT;
    int  y      = CW_USEDEFAULT;
    if (options.custom_title_bar_ && !owner) {
        RECT work{};
        if (SystemParametersInfoW(SPI_GETWORKAREA, 0, &work, 0)) {
            x = work.left + std::max(0L, (work.right - work.left - width) / 2);
            y = work.top + std::max(0L, (work.bottom - work.top - height) / 2);
        }
    }
    if (options.modal_ && owner) {
        RECT        ownerBounds{};
        MONITORINFO monitor{};
        monitor.cbSize = sizeof(monitor);
        if (GetWindowRect(owner->handle_, &ownerBounds) &&
            GetMonitorInfoW(
                MonitorFromWindow(owner->handle_, MONITOR_DEFAULTTONEAREST), &monitor)) {
            const auto& work = monitor.rcWork;
            if (options.resizable_) {
                RECT minimum{
                    0,
                    0,
                    MulDiv(options.min_width_, dpi, 96),
                    MulDiv(options.min_height_, dpi, 96)};
                if (!borderless_) {
                    AdjustWindowRectExForDpi(&minimum, style, FALSE, extended, dpi);
                }
                const auto margin = MulDiv(16, dpi, 96);
                const auto maxWidth =
                    std::max(minimum.right - minimum.left, work.right - work.left - margin);
                const auto maxHeight =
                    std::max(minimum.bottom - minimum.top, work.bottom - work.top - margin);
                width  = std::min(width, maxWidth);
                height = std::min(height, maxHeight);
            }
            x = std::clamp(
                ownerBounds.left + (ownerBounds.right - ownerBounds.left - width) / 2,
                work.left,
                std::max(work.left, work.right - width));
            y = std::clamp(
                ownerBounds.top + (ownerBounds.bottom - ownerBounds.top - height) / 2,
                work.top,
                std::max(work.top, work.bottom - height));
        }
    }
    if (options.anchor_) {
        MONITORINFO monitor{sizeof(MONITORINFO)};
        if (GetMonitorInfoW(
                MonitorFromWindow(owner ? owner->handle_ : nullptr, MONITOR_DEFAULTTOPRIMARY),
                &monitor)) {
            const auto& work = monitor.rcWork;
            const auto  rect = Detail::AnchorFrame(
                *options.anchor_,
                SkIRect::MakeLTRB(work.left, work.top, work.right, work.bottom),
                width,
                height);
            x      = rect.left();
            y      = rect.top();
            width  = rect.width();
            height = rect.height();
        }
    }
    const auto title  = ToWide(options.title_);
    const auto handle = CreateWindowExW(
        extended,
        kWindowClass,
        title.c_str(),
        style,
        x,
        y,
        width,
        height,
        owner ? owner->handle_ : nullptr,
        nullptr,
        instance,
        this);
    if (handle) {
        RefreshAppearance();
        if ((auxiliary || options.custom_title_bar_) &&
            options.render_mode_ != RenderMode::EXTERNAL) {
            const bool dropdown = options.popup_placement_.has_value();
            frame_              = std::make_unique<Win32Frame>(
                handle, layered_, dropdown, auxiliary && !dropdown && !options.layered_);
            if (!layered_ && !frame_->NativeCorners()) {
                /*
                 * The Windows 10 region API has no partial coverage. Preserve
                 * premultiplied alpha through both DXGI and raster presentation.
                 */
                extended |= useGpu ? WS_EX_NOREDIRECTIONBITMAP : WS_EX_LAYERED;
                SetLastError(0);
                if (SetWindowLongPtrW(handle, GWL_EXSTYLE, extended) || !GetLastError()) {
                    layered_ = true;
                    RequireClientAlpha();
                    SetWindowPos(
                        handle,
                        nullptr,
                        0,
                        0,
                        0,
                        0,
                        SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED);
                } else {
                    frame_.reset();
                }
            }
        }
        file_drop_ = std::make_unique<Win32FileDrop>(handle, *this);
        if (!layered_ && !options.popup_placement_ && options.backdrop_ != WindowBackdrop::NONE &&
            InstallBackdrop(handle, options.backdrop_)) {
            SetNativeBackdrop(options.backdrop_, WindowBackdropProvider::DWM);
        } else if (
            options.backdrop_ == WindowBackdrop::GLASS && (!options.layered_ || frameAlpha) &&
            !options.popup_placement_ && !GetAppearance().increased_contrast_ &&
            TryLegacyGlass(handle)) {
            SetNativeBackdrop(WindowBackdrop::GLASS, WindowBackdropProvider::WIN32_ACCENT);
        }
        if (useGpu) {
            gpu_ = CreateWin32GpuRenderer(
                handle, IsPerPixelTransparent(), next_gpu_backend_, !options.win32_gpu_);
            if (layered_ && !gpu_) {
                RestoreLayeredBitmap();
            }
        }
        if (!options.closable_) {
            if (const auto menu = GetSystemMenu(handle, FALSE)) {
                EnableMenuItem(menu, SC_CLOSE, MF_BYCOMMAND | MF_GRAYED);
            }
        }
        if (options.popup_placement_) {
            if (!owner || !PositionNativeToolPopup(*owner, *options.popup_placement_)) {
                DestroyNative();
                return;
            }
        } else {
            /*
             * Recheck after creation, when the owner's monitor DPI and native
             * nonclient constraints have resolved to an actual outer rectangle.
             */
            if (options.anchor_ && !PlaceNative(*options.anchor_)) {
                DestroyNative();
                return;
            }
        }

        /*
         * Establish focus and native paint dispatch immediately. Keep the HWND out of
         * desktop composition while the caller attaches its client and builds the UI.
         * External presenters own their visibility and never call PresentFrameSurface.
         */
        first_frame_pending_ = options.render_mode_ != RenderMode::EXTERNAL;
        if (first_frame_pending_) {
            const BOOL cloak = TRUE;
            startup_cloaked_ =
                SUCCEEDED(DwmSetWindowAttribute(handle, DWMWA_CLOAK, &cloak, sizeof(cloak)));
        }
        ShowWindow(
            handle,
            IsFocusable() && !options.popup_placement_ && !options.show_without_activation_
                ? SW_SHOW
                : SW_SHOWNOACTIVATE);
        UpdateMetrics();
    }
}

/**
 * @brief Keep the native nonclient area and the Skia client in the same color scheme.
 */
void Win32Window::RefreshAppearance() noexcept {
    auto appearance            = ReadWindowsAppearance(frame_dark_);
    appearance.reduced_motion_ = PrefersReducedMotion();
    const auto previous        = GetAppearance();
    if (!borderless_ && (appearance.dark_ != previous.dark_ ||
                         appearance.increased_contrast_ != previous.increased_contrast_)) {
        constexpr DWORD kUseImmersiveDarkMode = 20;
        const BOOL      dark                  = appearance.dark_ && !appearance.increased_contrast_;
        DwmSetWindowAttribute(handle_, kUseImmersiveDarkMode, &dark, sizeof(dark));
    }
    SetNativeAppearance(appearance);
}

/**
 * @brief Release the associated native window.
 */
Win32Window::~Win32Window() {
    DestroyNative();
}

/**
 * @brief Query whether a native handle is associated.
 * @return True for a successfully created window.
 */
bool Win32Window::IsValid() const noexcept {
    return handle_ != nullptr;
}

/**
 * @brief Report availability of separately composited Win32 dropdowns.
 * @return True on this backend.
 */
bool Win32Window::SupportsNativeToolPopup() const noexcept {
    return true;
}

/**
 * @brief Convert the parent's client anchor to physical screen pixels and move the tool HWND.
 * @param owner Parent Win32 window wrapper.
 * @param placement Desired placement in owner-relative logical pixels.
 * @return True when the popup is positioned without transferring activation.
 */
bool Win32Window::PositionNativeToolPopup(Window& owner, const ToolPopupPlacement& placement) {
    auto* parent = dynamic_cast<Win32Window*>(&owner);
    POINT origin{};
    if (!handle_ || !parent || !parent->handle_ || !ClientToScreen(parent->handle_, &origin)) {
        return false;
    }
    const float scale  = parent->GetFrameMetrics().scale_;
    const auto& anchor = placement.anchor_;
    const auto  screen = SkRect::MakeXYWH(
        origin.x + anchor.left() * scale,
        origin.y + anchor.top() * scale,
        anchor.width() * scale,
        anchor.height() * scale);
    RECT monitorAnchor{
        std::lround(screen.left()),
        std::lround(screen.top()),
        std::lround(screen.right()),
        std::lround(screen.bottom())};
    MONITORINFO monitor{};
    monitor.cbSize = sizeof(monitor);
    if (!GetMonitorInfoW(MonitorFromRect(&monitorAnchor, MONITOR_DEFAULTTONEAREST), &monitor)) {
        return false;
    }
    const auto& work   = monitor.rcWork;
    const auto  result = PlaceToolPopup(
        screen,
        SkSize::Make(
            std::min(placement.size_.width(), 16384.f) * scale,
            std::min(placement.size_.height(), 16384.f) * scale),
        SkRect::MakeLTRB(work.left, work.top, work.right, work.bottom),
        placement.align_right_,
        placement.beside_);
    if (!result) {
        return false;
    }
    const auto rounded = result->round();
    RECT       current{};
    if (GetWindowRect(handle_, &current) && current.left == rounded.left() &&
        current.top == rounded.top() && current.right == rounded.right() &&
        current.bottom == rounded.bottom()) {
        return true;
    }
    return SetWindowPos(
        handle_,
        nullptr,
        rounded.left(),
        rounded.top(),
        std::max(1, rounded.width()),
        std::max(1, rounded.height()),
        SWP_NOACTIVATE | SWP_NOZORDER | SWP_NOOWNERZORDER);
}

/**
 * @brief Store the window owner on creation and dispatch its messages.
 * @param handle Native window handle.
 * @param message Native message kind.
 * @param wParam Message-specific word.
 * @param lParam Message-specific data.
 * @return Native message result.
 */
LRESULT CALLBACK
Win32Window::HandleMessage(HWND handle, UINT message, WPARAM wParam, LPARAM lParam) {
    auto* self = reinterpret_cast<Win32Window*>(GetWindowLongPtrW(handle, GWLP_USERDATA));
    if (message == WM_NCCREATE) {
        const auto* create = reinterpret_cast<const CREATESTRUCTW*>(lParam);
        self               = static_cast<Win32Window*>(create->lpCreateParams);
        SetWindowLongPtrW(handle, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
        self->handle_ = handle;
    }
    if (message == WM_NCDESTROY && self) {
        SetWindowLongPtrW(handle, GWLP_USERDATA, 0);
        self->handle_ = nullptr;
        self->Close();
        self = nullptr;
    }
    if (self) {
        /*
         * Native dispatch can enter a nested loop that closes this window.
         */
        const auto retained = self->weak_from_this().lock();
        return self->DispatchNativeMessage(message, wParam, lParam);
    }
    return DefWindowProcW(handle, message, wParam, lParam);
}

/**
 * @brief Translate resize, exposure, DPI and primary-pointer messages.
 * @param message Native message kind.
 * @param wParam Message-specific word.
 * @param lParam Message-specific data.
 * @return Native message result.
 */
LRESULT Win32Window::DispatchNativeMessage(UINT message, WPARAM wParam, LPARAM lParam) {
    if (message == WM_UNICHAR && wParam == UNICODE_NOCHAR) {
        return TRUE;
    }
    if (message == WM_CHAR || message == WM_UNICHAR || message == WM_KEYDOWN ||
        message == WM_IME_CHAR || message == WM_IME_KEYDOWN ||
        (message >= WM_IME_STARTCOMPOSITION && message <= WM_IME_COMPOSITION)) {
        if (canceling_composition_ || !HasNativeKeyboardFocus()) {
            return 0;
        }
        SynchronizeEditorFocus();
        if (!handle_ || IsClosed() || !HasNativeKeyboardFocus()) {
            return 0;
        }
    }
    switch (message) {
    case WM_GETOBJECT:
        if (Win32Accessibility::HandlesRequest(lParam)) {
            if (!accessibility_ && handle_ && !IsClosed() && HasClient()) {
                accessibility_.reset(new (std::nothrow)
                                         Win32Accessibility(handle_, weak_from_this()));
            }
            if (accessibility_) {
                return accessibility_->Respond(handle_, wParam, lParam);
            }
        }
        break;
    case WM_MOUSEACTIVATE:
        if (IsInputBlocked()) {
            return MA_NOACTIVATEANDEAT;
        }
        if (GetWindowLongPtrW(handle_, GWL_EXSTYLE) & WS_EX_NOACTIVATE) {
            return MA_NOACTIVATE;
        }
        break;
    case kVerticalBlankResult:
        if (output_ && vertical_blank_ && wParam == display_generation_) {
            if (lParam) {
                if (auto delivered = vertical_blank_->TakeDeliveryTime(wParam)) {
                    SignalVSync({}, {}, delivered);
                }
            } else {
                std::exchange(output_, nullptr)->Release();
                DiscardNativeVSync();
            }
        }
        return 0;
    case WM_WINDOWPOSCHANGING: {
        const auto result   = DefWindowProcW(handle_, message, wParam, lParam);
        auto&      position = *reinterpret_cast<WINDOWPOS*>(lParam);

        /*
         * An opaque host composition visual retains the preceding frame itself.
         * Copying the HWND bitmap during resize needlessly synchronizes with DWM.
         */
        if (!(position.flags & SWP_NOSIZE) && gpu_ && !gpu_->GetNativeDrawable() &&
            !IsPerPixelTransparent()) {
            position.flags |= SWP_NOCOPYBITS;
            return result;
        }

        /*
         * Preserve the last client pixels during right/bottom edge drags. Only
         * suppress the copy when resizing also moves the origin (left/top drag,
         * Snap or restore), where Windows can briefly shift the previous frame.
         */
        RECT previous{};
        if (!(position.flags & (SWP_NOSIZE | SWP_NOMOVE)) &&
            GetRequestedRenderMode() != RenderMode::EXTERNAL && GetWindowRect(handle_, &previous) &&
            (position.x != previous.left || position.y != previous.top) &&
            (position.cx != previous.right - previous.left ||
             position.cy != previous.bottom - previous.top)) {
            position.flags |= SWP_NOCOPYBITS;
        }
        return result;
    }
    case WM_WINDOWPOSCHANGED: {
        /*
         * Dispatch WM_SIZE before updating shadow strips. The client must
         * already cover the new rectangle while the perimeter is rasterized.
         */
        const auto result = DefWindowProcW(handle_, message, wParam, lParam);
        if (frame_ && !first_frame_pending_ && !IsClosed()) {
            frame_->Sync();
        }
        return result;
    }
    case WM_GETMINMAXINFO: {
        const auto result   = DefWindowProcW(handle_, message, wParam, lParam);
        auto&      bounds   = *reinterpret_cast<MINMAXINFO*>(lParam);
        const auto dpi      = LayoutDpi();
        const auto style    = static_cast<DWORD>(GetWindowLongPtrW(handle_, GWL_STYLE));
        const auto extended = static_cast<DWORD>(GetWindowLongPtrW(handle_, GWL_EXSTYLE));
        RECT       frame{};
        if (borderless_) {
            MONITORINFO monitor{};
            monitor.cbSize = sizeof(monitor);
            if (GetMonitorInfoW(MonitorFromWindow(handle_, MONITOR_DEFAULTTONEAREST), &monitor)) {
                bounds.ptMaxPosition = {
                    monitor.rcWork.left - monitor.rcMonitor.left,
                    monitor.rcWork.top - monitor.rcMonitor.top};
                bounds.ptMaxSize = {
                    monitor.rcWork.right - monitor.rcWork.left,
                    monitor.rcWork.bottom - monitor.rcWork.top};
            }
        } else {
            AdjustWindowRectExForDpi(&frame, style, FALSE, extended, dpi);
        }
        const auto chromeX = frame.right - frame.left;
        const auto chromeY = frame.bottom - frame.top;
        if (min_size_.x) {
            bounds.ptMinTrackSize.x = MulDiv(min_size_.x, dpi, 96) + chromeX;
        }
        if (min_size_.y) {
            bounds.ptMinTrackSize.y = MulDiv(min_size_.y, dpi, 96) + chromeY;
        }
        if (max_size_.x) {
            bounds.ptMaxTrackSize.x = MulDiv(max_size_.x, dpi, 96) + chromeX;
            bounds.ptMaxSize.x      = std::min(bounds.ptMaxSize.x, bounds.ptMaxTrackSize.x);
        }
        if (max_size_.y) {
            bounds.ptMaxTrackSize.y = MulDiv(max_size_.y, dpi, 96) + chromeY;
            bounds.ptMaxSize.y      = std::min(bounds.ptMaxSize.y, bounds.ptMaxTrackSize.y);
        }
        return result;
    }
    case WM_SYSCOMMAND: {
        const auto command = wParam & 0xfff0u;
        if (IsInputBlocked() ||
            (command == SC_CLOSE && !AllowsFrameAction(WindowFrameAction::CLOSE)) ||
            (command == SC_MINIMIZE && !AllowsFrameAction(WindowFrameAction::MINIMIZE)) ||
            (command == SC_MAXIMIZE && !AllowsFrameAction(WindowFrameAction::MAXIMIZE)) ||
            (!draggable_window_ && command == SC_MOVE) || (!resizable_ && command == SC_SIZE)) {
            return 0;
        }

        /*
         * System-menu and keyboard commands must obey the same policy as
         * custom title bar buttons. DefWindowProc would activate this HWND.
         */
        if (!IsFocusable()) {
            if (command == SC_MAXIMIZE) {
                static_cast<void>(Maximize());
                return 0;
            }
            if (command == SC_MINIMIZE) {
                static_cast<void>(Minimize());
                return 0;
            }
            if (command == SC_RESTORE) {
                static_cast<void>(Restore());
                return 0;
            }
        }
        break;
    }
    case WM_NCCALCSIZE: {
        /*
         * Let the system account for normal decorations first. A borderless
         * client always occupies the full proposed window rectangle.
         */
        const auto result = borderless_ ? 0 : DefWindowProcW(handle_, message, wParam, lParam);
        if (wParam) {
            PrepareResize(*reinterpret_cast<const NCCALCSIZE_PARAMS*>(lParam));
        }
        return result;
    }
    case WM_NCHITTEST:
        if (borderless_) {
            if (!resizable_ || IsZoomed(handle_)) {
                return HTCLIENT;
            }
            RECT bounds{};
            if (!GetWindowRect(handle_, &bounds)) {
                return HTCLIENT;
            }
            const auto dpi   = LayoutDpi();
            const auto edgeX = GetSystemMetricsForDpi(SM_CXSIZEFRAME, dpi);
            const auto edgeY = GetSystemMetricsForDpi(SM_CYSIZEFRAME, dpi);
            const auto x     = GET_X_LPARAM(lParam);
            const auto y     = GET_Y_LPARAM(lParam);
            const bool left  = x < bounds.left + edgeX;
            const bool right = x >= bounds.right - edgeX;
            if (y < bounds.top + edgeY) {
                return left ? HTTOPLEFT : right ? HTTOPRIGHT : HTTOP;
            }
            if (y >= bounds.bottom - edgeY) {
                return left ? HTBOTTOMLEFT : right ? HTBOTTOMRIGHT : HTBOTTOM;
            }
            return left ? HTLEFT : right ? HTRIGHT : HTCLIENT;
        }
        if (!draggable_window_) {
            const auto hit = DefWindowProcW(handle_, message, wParam, lParam);
            return hit == HTCAPTION ? HTCLIENT : hit;
        }
        break;
    case WM_CLOSE: static_cast<void>(RequestClose()); return 0;
    case WM_IME_SETCONTEXT:

        /*
         * IMM can activate its context before the HWND receives WM_SETFOCUS.
         */
        if (editor_enabled_ || (wParam && QueryTextInput(TextInputQuery::SUMMARY).enabled_)) {
            lParam &= ~ISC_SHOWUICOMPOSITIONWINDOW;
        }
        break;
    case WM_IME_STARTCOMPOSITION:
        if (editor_enabled_) {
            character_input_.Reset();
            ime_session_.Begin();
        }
        break;
    case WM_IME_COMPOSITION:
        if (!ime_session_.AcceptsText() || HandleComposition(lParam)) {
            return 0;
        }
        break;
    case WM_IME_ENDCOMPOSITION:
        if (!ime_session_.AcceptsText()) {
            return 0;
        }
        if (editor_enabled_) {
            TextInputEvent event;
            event.type_ = TextInputEvent::Type::UNMARK;
            DispatchTextInput(event);
        }
        break;
    case WM_IME_KEYDOWN:
        character_input_.Reset();
        if (editor_enabled_) {
            ime_session_.OnImeKey();
        }
        break;
    case WM_SYSKEYDOWN:

        /*
         * Offer unclaimed Alt shortcuts only outside text entry. Preserve native
         * system keys (including Alt+F4) and AltGr input.
         */
        if (editor_enabled_ || !(GetKeyState(VK_MENU) & 0x8000) ||
            (GetKeyState(VK_CONTROL) & 0x8000) ||
            !((wParam >= '0' && wParam <= '9') || (wParam >= 'A' && wParam <= 'Z'))) {
            break;
        }
        [[fallthrough]];
    case WM_KEYUP:
    case WM_SYSKEYUP:
    case WM_KEYDOWN:  {
        const bool pressed = message == WM_KEYDOWN || message == WM_SYSKEYDOWN;
        if (pressed) {
            character_input_.Reset();
        }
        if (pressed && editor_enabled_ && wParam == VK_PROCESSKEY) {
            ime_session_.OnImeKey();
        }
        const bool shift   = (GetKeyState(VK_SHIFT) & 0x8000) != 0;
        const bool control = (GetKeyState(VK_CONTROL) & 0x8000) != 0;
        const bool letter  = wParam >= 'A' && wParam <= 'Z';

        /*
         * Keep the same non-text navigation and numeric symbols as XKB. Unhandled
         * events still go to the focused control through GetCommand.
         */
        const auto toolKey = wParam == VK_RETURN                               ? 13u
                             : wParam == VK_TAB                                ? 9u
                             : wParam == VK_UP                                 ? 0xff52u
                             : wParam == VK_DOWN                               ? 0xff54u
                             : wParam == VK_LEFT                               ? 0xff51u
                             : wParam == VK_RIGHT                              ? 0xff53u
                             : wParam == VK_BACK                               ? 8u
                             : wParam == VK_DELETE                             ? 0xffffu
                             : wParam == VK_OEM_MINUS || wParam == VK_SUBTRACT ? 0x2du
                             : wParam == VK_OEM_COMMA                          ? 0x2cu
                             : wParam == VK_OEM_PLUS                           ? 0x3du
                             : wParam == VK_OEM_2 || wParam == VK_DIVIDE       ? 0x2fu
                             : wParam == VK_SPACE                              ? 0x20u
                             : wParam >= VK_NUMPAD0 && wParam <= VK_NUMPAD9
                                 ? static_cast<std::uint32_t>('0' + wParam - VK_NUMPAD0)
                                 : 0u;
        if (((letter && (control || !editor_enabled_)) ||
             (control && (wParam == VK_TAB || (wParam >= '1' && wParam <= '9'))) ||
             (wParam == VK_SHIFT && (!editor_enabled_ || !pressed)) ||
             (!editor_enabled_ &&
              (toolKey || wParam == VK_ESCAPE || wParam == VK_HOME || wParam == VK_F2 ||
               wParam == VK_PRIOR || wParam == VK_NEXT || wParam == VK_DECIMAL ||
               wParam == VK_OEM_PERIOD || (wParam >= '0' && wParam <= '9')))) &&
            DispatchKeyInput(
                {.code_    = static_cast<std::uint32_t>((lParam >> 16) & 0xff),
                 .symbol_  = toolKey                   ? toolKey
                             : wParam == VK_SHIFT      ? 0xffe1u
                             : wParam == VK_HOME       ? 0xff50u
                             : wParam == VK_PRIOR      ? 0xff55u
                             : wParam == VK_NEXT       ? 0xff56u
                             : wParam == VK_F2         ? 0xffbfu
                             : wParam == VK_DECIMAL    ? 0xffaeu
                             : wParam == VK_OEM_PERIOD ? 0x2eu
                                                       : static_cast<std::uint32_t>(wParam),
                 .pressed_ = wParam == VK_SHIFT ? shift : pressed,
                 .shift_   = shift,
                 .control_ = control,
                 .alt_     = (GetKeyState(VK_MENU) & 0x8000) != 0,
                 .super_   = ((GetKeyState(VK_LWIN) | GetKeyState(VK_RWIN)) & 0x8000) != 0})) {
            return 0;
        }
        if (!pressed) {
            break;
        }
        if (const auto command = GetCommand(wParam, editor_enabled_, shift)) {
            if (DispatchTextInput(MakeTextCommand(*command, shift))) {
                return 0;
            }
        }
        break;
    }
    case WM_IME_CHAR:
        if (!ime_session_.AcceptsText()) {
            return 0;
        }
        if (editor_enabled_) {
            ime_session_.ObserveText();
        }

        /*
         * This is a Unicode HWND. Interpret IMM's character as the UTF-16 unit it supplies.
         */
        [[fallthrough]];
    case WM_CHAR:
    case WM_UNICHAR:
        if (editor_enabled_) {
            DispatchCharacter(message, wParam, lParam);
            return 0;
        }
        if (message == WM_UNICHAR) {
            return 0;
        }
        break;
    case WM_ERASEBKGND: return 1;
    case WM_SETCURSOR:
        if (LOWORD(lParam) == HTCLIENT && !IsInputBlocked()) {
            ::SetCursor(client_cursor_);
            return TRUE;
        }
        break;
    case WM_MOUSELEAVE:
        pointer_tracking_ = false;
        DispatchPointerLeave();
        return 0;
    case WM_TIMER:
        if (wParam == kMinimizedBufferTimer && !lParam) {
            /*
             * Ignore a stale message after a quick restore or a new minimize.
             * A nested paint borrows the frame until the outer WM_PAINT returns.
             */
            if (trim_after_ && GetTickCount64() >= trim_after_ && !paint_dc_) {
                KillTimer(handle_, kMinimizedBufferTimer);
                trim_after_ = 0;
                if (gpu_ && IsIconic(handle_)) {
                    gpu_->ReleaseMinimizedBuffers();
                }
            }
            return 0;
        }
        if (wParam == kResizeBackingTimer && !lParam) {
            /*
             * A queued timer can outlive GPU fallback. Only dispatch to the current renderer.
             */
            if (gpu_) {
                gpu_->OnResizeTimer();
            }
            return 0;
        }
        break;
    case kWin32GpuDrawableExposed:
        if (wParam && gpu_ && gpu_->GetNativeDrawable() == reinterpret_cast<HWND>(wParam) &&
            !gpu_drawable_exposed_) {
            gpu_drawable_exposed_ = true;
            RedrawWindow(handle_, nullptr, nullptr, RDW_INTERNALPAINT | RDW_NOCHILDREN);
        }
        return 0;
    case WM_PAINT: {
        /*
         * ShowWindow and placement can force a synchronous paint before client attachment.
         * Leave the geometry request pending. A deliberately clientless window still gets
         * its background on the first scheduled application paint.
         */
        if (first_frame_pending_ && !HasClient() && !HasPendingNativePaint()) {
            ValidateRect(handle_, nullptr);
            return 0;
        }
        const auto window      = handle_;
        const auto revision    = GetPlacementRevision();
        const auto paintClient = [&] {
            PAINTSTRUCT paint{};
            const auto  previousDc = std::exchange(paint_dc_, BeginPaint(window, &paint));

            /*
             * A clipped host can have an empty paint rectangle even when the child needs pixels.
             */
            const bool exposed = std::exchange(gpu_drawable_exposed_, false) ||
                                 (!layered_ && !IsRectEmpty(&paint.rcPaint));

            /*
             * WM_SIZE can synchronously enter WM_PAINT ahead of a queued DXGI
             * message. Use an already completed animation tick in this paint.
             * Never wait for a new tick or consume a clock-only subscription.
             */
            if (!previousDc && resize_pending_ && HasPendingDisplayPaint() && output_ &&
                vertical_blank_) {
                if (auto delivered = vertical_blank_->TakeDeliveryTime(display_generation_)) {
                    SignalVSync({}, {}, delivered);
                }
            }

            /*
             * A callback may supersede the proposed size. Apply that request only
             * after the outer SetWindowPos has installed its original rectangle.
             * The retry below then obtains a DC for the final client extent.
             */
            bool superseded = false;
            if (!previousDc && !preparing_resize_ && deferred_client_size_) {
                const auto requested = *std::exchange(deferred_client_size_, std::nullopt);
                static_cast<void>(SetClientSize(requested.cx, requested.cy));
                superseded = revision != GetPlacementRevision();
            }

            /*
             * Keep client drawing in the native paint procedure. The first paint
             * fills the detached backing and the matching size paint publishes it.
             */
            auto* resize = preparing_resize_ || resize_frame_.surface_ ? &resize_frame_ : nullptr;
            if (!superseded) {
                PaintFromNativeCallback(exposed || preparing_resize_, resize);
            }
            paint_dc_ = previousDc;
            EndPaint(window, &paint);
        };
        paintClient();

        /*
         * A nested resize invalidates both the acquired surface and the old DC's clip.
         * Retry once after releasing them. Further changes stay queued for the next paint.
         */
        if (!preparing_resize_ && !paint_dc_ && resize_pending_ &&
            revision != GetPlacementRevision() && handle_ == window && !IsClosed() &&
            !IsIconic(window)) {
            InvalidateRect(window, nullptr, FALSE);
            paintClient();
        }
        return 0;
    }
    case WM_DPICHANGED: {
        /*
         * SetWindowPos can synchronously dispatch WM_NCCALCSIZE, WM_SIZE and WM_PAINT.
         * Use the new density throughout, including a detached prepaint of the future client.
         */
        pending_dpi_ = LOWORD(wParam);
        if (lParam) {
            const RECT bounds = *reinterpret_cast<const RECT*>(lParam);
            if (bounds.right > bounds.left && bounds.bottom > bounds.top) {
                UINT flags = SWP_NOZORDER | SWP_NOACTIVATE;
                if (GetRequestedRenderMode() != RenderMode::EXTERNAL && pending_dpi_ &&
                    pending_dpi_ / 96.f != metrics_.scale_) {
                    flags |= SWP_NOCOPYBITS;
                }
                SetWindowPos(
                    handle_,
                    nullptr,
                    bounds.left,
                    bounds.top,
                    bounds.right - bounds.left,
                    bounds.bottom - bounds.top,
                    flags);
            }
        }

        /*
         * An unchanged physical rectangle need not produce WM_SIZE. A nested, newer
         * notification may already have consumed the transition.
         */
        if (pending_dpi_) {
            UpdateMetrics();
            pending_dpi_ = 0;
            if (frame_ && !first_frame_pending_ && !IsClosed()) {
                frame_->Sync();
            }
        }
        return 0;
    }
    case WM_DISPLAYCHANGE:
        UpdateMetrics(true);
        RequestFrame();
        break;
    case WM_SETTINGCHANGE:
        if (wParam == SPI_SETWHEELSCROLLLINES || wParam == SPI_SETWHEELSCROLLCHARS || wParam == 0) {
            wheel_settings_.Refresh();
        }
        if (const auto dpi = GetDpiForWindow(handle_);
            !pending_dpi_ && dpi && dpi / 96.f != metrics_.scale_) {
            UpdateMetrics();
            if (frame_ && !first_frame_pending_ && !IsClosed()) {
                frame_->Sync();
            }
        }
        RefreshAppearance();
        break;
    case WM_THEMECHANGED:
    case WM_SYSCOLORCHANGE:
    case WM_DWMCOLORIZATIONCOLORCHANGED: RefreshAppearance(); break;
    case WM_MOVE:
        NotifyDesktopPlacementChanged();

        /*
         * UpdateMetrics handles any accompanying resize, DPI or monitor change.
         */
        if (NeedsPaintOnWindowMove()) {
            RequestFrame();
        }
        UpdateMetrics();
        break;
    case WM_SIZING:

        /*
         * The system move loop also covers caption moves and snap animations.
         * Only an edge sizing notification opts into synchronous modal paints.
         */
        sizing_ = true;
        break;
    case WM_EXITSIZEMOVE:
        if (!std::exchange(sizing_, false)) {
            break;
        }
        UpdateMetrics();
        if (resize_pending_ && !IsClosed() && !IsIconic(handle_)) {
            /*
             * The last GPU acquisition may have missed the modal loop's final WM_PAINT.
             */
            RetryGeometryFrame();
            ScheduleNativePaint();
            if (!paint_dc_) {
                RedrawWindow(handle_, nullptr, nullptr, RDW_UPDATENOW | RDW_NOCHILDREN);
            }
        }
        return 0;
    case WM_SIZE:
        if (wParam == SIZE_MINIMIZED) {
            ReleaseTileCaches();
            if (!trim_after_ && HasPresentationBuffers() &&
                SetTimer(handle_, kMinimizedBufferTimer, kMinimizeGraceMs, nullptr)) {
                trim_after_ = GetTickCount64() + kMinimizeGraceMs;
            }
        } else if (std::exchange(trim_after_, 0)) {
            KillTimer(handle_, kMinimizedBufferTimer);
        }
        if (wParam != SIZE_RESTORED) {
            sizing_ = false;
        }
        UpdateMetrics();
        return 0;
    case WM_SETFOCUS:
        SetNativeKeyboardFocus(true);
        UpdateTextInput();
        break;
    case WM_KILLFOCUS:
        SetNativeKeyboardFocus(false);
        CancelTextComposition();
        UpdateTextInput();

        /*
         * Moving focus into a browser child keeps the window's active mouse gesture.
         */
        if (IsChild(handle_, reinterpret_cast<HWND>(wParam))) {
            break;
        }
        [[fallthrough]];
#if defined(WM_POINTERDOWN) && _WIN32_WINNT >= 0x0602
    case WM_POINTERDOWN:
    case WM_POINTERUPDATE: {
        /*
         * Leave dispatch to DefWindowProc so each sample is delivered exactly once.
         */
        POINTER_PEN_INFO pen{};
        if (GetPointerPenInfo(GET_POINTERID_WPARAM(wParam), &pen) &&
            (pen.pointerInfo.pointerFlags & POINTER_FLAG_PRIMARY)) {
            pen_pressure_ = (pen.penMask & PEN_MASK_PRESSURE) && pen.pressure
                                ? std::clamp(pen.pressure / 1024.f, .01f, 1.f)
                                : 1.f;
        }
        break;
    }
    case WM_POINTERUP:
    case WM_POINTERLEAVE:
    case WM_POINTERCAPTURECHANGED: pen_pressure_ = 1.f; break;
#endif
    case WM_CAPTURECHANGED:
    case WM_CANCELMODE:
        if (pressed_ || HasAuxiliaryDrag()) {
            pressed_ = false;
            press_screen_.reset();
            DispatchPointer({PointerEvent::Type::CANCEL});
            if (handle_ && GetCapture() == handle_) {
                ReleaseCapture();
            }
        }
        break;
    case WM_MOUSEWHEEL:
    case WM_MOUSEHWHEEL: {
        POINT point{GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)};
        if (ScreenToClient(handle_, &point)) {
            if (const auto event = wheel_settings_.Translate(
                    message, wParam, point.x / metrics_.scale_, point.y / metrics_.scale_)) {
                DispatchPointer(*event);
            }
        }
        return 0;
    }
    case WM_MBUTTONDOWN:
    case WM_MBUTTONDBLCLK:
    case WM_MBUTTONUP:
    case WM_RBUTTONDOWN:
    case WM_RBUTTONDBLCLK:
    case WM_RBUTTONUP:     {
        /*
         * Unclaimed presses continue to DefWindowProc and WM_CONTEXTMENU.
         * End the logical drag before releasing the reentrant native grab.
         */
        const bool down = message != WM_RBUTTONUP && message != WM_MBUTTONUP;
        const bool middle =
            message == WM_MBUTTONDOWN || message == WM_MBUTTONDBLCLK || message == WM_MBUTTONUP;
        const auto   window = handle_;
        PointerEvent event{
            down ? PointerEvent::Type::DOWN : PointerEvent::Type::UP,
            GET_X_LPARAM(lParam) / metrics_.scale_,
            GET_Y_LPARAM(lParam) / metrics_.scale_};
        event.control_          = (wParam & MK_CONTROL) != 0;
        event.extend_selection_ = (wParam & MK_SHIFT) != 0;
        event.button_ = middle ? PointerEvent::Button::MIDDLE : PointerEvent::Button::SECONDARY;
        if (!pressed_ && DispatchAuxiliaryButton(event)) {
            if (window && handle_ == window && !IsClosed()) {
                if (HasAuxiliaryDrag()) {
                    SetCapture(window);
                } else if (!down && GetCapture() == window) {
                    ReleaseCapture();
                }
            }
            return 0;
        }
        break;
    }
    case WM_CONTEXTMENU: {
        POINT point{GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)};
        if (lParam != -1 && ScreenToClient(handle_, &point)) {
            DispatchPointer(
                {PointerEvent::Type::CONTEXT_MENU,
                 point.x / metrics_.scale_,
                 point.y / metrics_.scale_});
            return 0;
        }
        break;
    }
    case WM_LBUTTONDOWN:
    case WM_LBUTTONDBLCLK:
    case WM_LBUTTONUP:
    case WM_MOUSEMOVE:     {
        if (!pointer_tracking_) {
            TRACKMOUSEEVENT track{sizeof(TRACKMOUSEEVENT), TME_LEAVE, handle_, 0};
            pointer_tracking_ = TrackMouseEvent(&track);
        }
        const POINT  point{GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)};
        PointerEvent event{
            PointerEvent::Type::MOVE, point.x / metrics_.scale_, point.y / metrics_.scale_};
        event.extend_selection_ = (wParam & MK_SHIFT) != 0;
        event.toggle_selection_ = (wParam & MK_CONTROL) != 0;
        event.control_          = event.toggle_selection_;

        /*
         * Use pen pressure only for synthetic pen mouse messages, never for a real mouse.
         */
        if ((GetMessageExtraInfo() & 0xffffff80) == 0xff515700) {
            event.pressure_ = pen_pressure_;
        }
        if (HasAuxiliaryDrag() && message != WM_MOUSEMOVE) {
            return 0;
        }
        if (message == WM_LBUTTONDOWN || message == WM_LBUTTONDBLCLK) {
            if (IsClosed() || IsInputBlocked()) {
                return 0;
            }
            const auto window         = handle_;
            auto       screen         = point;
            const bool hasScreenPoint = ClientToScreen(window, &screen);
            if (IsFocusable() && IsChild(window, GetFocus())) {
                SetFocus(window);
            }

            /*
             * Focus and capture changes can run application callbacks synchronously.
             */
            if (IsClosed() || IsInputBlocked() || handle_ != window) {
                return 0;
            }
            pressed_            = true;
            double_click_press_ = message == WM_LBUTTONDBLCLK;
            press_screen_       = hasScreenPoint ? std::optional(screen) : std::nullopt;
            SetCapture(window);
            if (!pressed_ || IsClosed() || IsInputBlocked() || handle_ != window) {
                pressed_ = false;
                press_screen_.reset();
                if (GetCapture() == window) {
                    ReleaseCapture();
                }
                return 0;
            }
            event.type_ = PointerEvent::Type::DOWN;
        } else if (message == WM_LBUTTONUP) {
            if (!pressed_) {
                return 0;
            }
            pressed_ = false;
            press_screen_.reset();
            if (GetCapture() == handle_) {
                ReleaseCapture();
            }
            event.type_ = PointerEvent::Type::UP;
        }
        DispatchPointer(event);
        return 0;
    }
    }
    return DefWindowProcW(handle_, message, wParam, lParam);
}

/**
 * @brief Prepare newly exposed client pixels before Windows can composite black margins.
 * @param bounds Final proposed client rectangle and positioning flags.
 */
void Win32Window::PrepareResize(const NCCALCSIZE_PARAMS& bounds) noexcept {
    /*
     * Child swap chains acquire from the live HWND. Only offscreen raster
     * surfaces and detached composition chains can target a future extent.
     */
    if (first_frame_pending_ || preparing_resize_ || paint_dc_ || resize_frame_.surface_ ||
        IsClosed() || !HasClient() || !IsWindowVisible(handle_) || IsIconic(handle_) ||
        !bounds.lppos || (bounds.lppos->flags & (SWP_NOSIZE | SWP_NOREDRAW)) ||
        GetRequestedRenderMode() == RenderMode::EXTERNAL || (gpu_ && gpu_->GetNativeDrawable())) {
        return;
    }

    /*
     * A shrinking left or top edge can invalidate all previously copied
     * pixels. Prepare both directions, skipping moves and empty drawables.
     */
    const auto& client = bounds.rgrc[0];
    const int   width  = client.right - client.left;
    const int   height = client.bottom - client.top;
    const auto  target =
        Detail::Win32ClientMetrics(metrics_, width, height, GetDpiForWindow(handle_), pending_dpi_);
    if (!target.IsDrawable() || target.MatchesFrame(metrics_)) {
        return;
    }
    preparing_resize_      = true;
    resize_pending_        = true;
    resize_frame_.metrics_ = target;
    RequestGeometryFrame();
    RedrawWindow(handle_, nullptr, nullptr, RDW_INTERNALPAINT | RDW_NOCHILDREN | RDW_UPDATENOW);
    preparing_resize_ = false;

    /*
     * Unframed DirectComposition clients need no extra Skia work on commit.
     * Complete their detached buffer before Windows exposes the new area.
     */
    if (resize_frame_.surface_ && gpu_ && !frame_ && !IsClosed()) {
        gpu_->PrepareResize(*resize_frame_.surface_);
    }
}

/**
 * @brief DPI for native hit tests and logical sizes, including a proposed WM_DPICHANGED extent.
 * @return Dots per inch used to convert window metrics.
 */
UINT Win32Window::LayoutDpi() const noexcept {
    if (pending_dpi_) {
        return pending_dpi_;
    }
    if (const auto dpi = GetDpiForWindow(handle_)) {
        return dpi;
    }
    return metrics_.IsDrawable() ? static_cast<UINT>(std::lround(metrics_.scale_ * 96))
                                 : GetDpiForSystem();
}

/**
 * @brief Cache DPI and active monitor mode whenever Win32 reports a change.
 * @param displayChanged True when the current monitor's display configuration changed.
 */
void Win32Window::UpdateMetrics(bool displayChanged) noexcept {
    RECT rect{};
    if (!handle_ || IsClosed() || !GetClientRect(handle_, &rect)) {
        return;
    }
    const auto previous = metrics_;
    const bool iconic   = IsIconic(handle_) != FALSE;
    metrics_            = Detail::Win32ClientMetrics(
        previous,
        iconic ? 0 : rect.right - rect.left,
        iconic ? 0 : rect.bottom - rect.top,
        GetDpiForWindow(handle_),
        pending_dpi_);
    const auto handle = MonitorFromWindow(handle_, MONITOR_DEFAULTTONEAREST);
    if (displayChanged || handle != monitor_) {
        UpdateOutput(handle);

        /*
         * A clock can become available on the new monitor even at the same size and DPI.
         */
        RequestFrame();
        metrics_.refresh_hz_ = 0;
        MONITORINFOEXW monitor{};
        monitor.cbSize = sizeof(monitor);
        DEVMODEW mode{};
        mode.dmSize = sizeof(mode);
        if (GetMonitorInfoW(handle, reinterpret_cast<MONITORINFO*>(&monitor)) &&
            EnumDisplaySettingsW(monitor.szDevice, ENUM_CURRENT_SETTINGS, &mode) &&
            mode.dmDisplayFrequency > 1) {
            metrics_.refresh_hz_ = static_cast<float>(mode.dmDisplayFrequency);
        }
    }
    const bool sizeChanged = metrics_.pixel_width_ != previous.pixel_width_ ||
                             metrics_.pixel_height_ != previous.pixel_height_;
    if (sizeChanged || metrics_.scale_ != previous.scale_) {
        resize_pending_ = GetRequestedRenderMode() != RenderMode::EXTERNAL;
        RequestGeometryFrame();
        if (metrics_.pixel_width_ > 0 && metrics_.pixel_height_ > 0) {
            if (const auto drawable = sizeChanged && gpu_ ? gpu_->GetNativeDrawable() : nullptr) {
                /*
                 * Match the host before its next paint, preserving child visibility and stacking.
                 */
                SetWindowPos(
                    drawable,
                    nullptr,
                    0,
                    0,
                    metrics_.pixel_width_,
                    metrics_.pixel_height_,
                    SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
            }
            if (!paint_dc_ && resize_pending_ && (sizing_ || IsWindowVisible(handle_))) {
                /*
                 * Maximize, restore, Snap and DPI changes also need the new frame before
                 * returning to Windows, even when a GPU child clips the host update region.
                 */
                RedrawWindow(
                    handle_,
                    nullptr,
                    nullptr,
                    RDW_INVALIDATE | RDW_INTERNALPAINT | RDW_NOCHILDREN | RDW_UPDATENOW);
            } else {
                ScheduleNativePaint();
            }
        }
    }
}

/**
 * @brief Match a Win32 monitor to its DXGI adapter output.
 * @param monitor Current native monitor handle.
 */
void Win32Window::UpdateOutput(HMONITOR monitor) noexcept {
    ++display_generation_;
    ResetVSync();
    const XOS::Common::ScopeExit discardUnavailable([this]() noexcept {
        if (!output_) {
            DiscardNativeVSync();
        }
    });
    if (auto* previous = std::exchange(output_, nullptr)) {
        previous->Release();
    }
    monitor_ = monitor;
    if (!monitor_) {
        return;
    }
    IDXGIFactory1* factory = nullptr;
    if (FAILED(CreateDXGIFactory1(IID_PPV_ARGS(&factory)))) {
        return;
    }
    for (UINT adapterIndex = 0; !output_; ++adapterIndex) {
        IDXGIAdapter1* adapter = nullptr;
        if (FAILED(factory->EnumAdapters1(adapterIndex, &adapter))) {
            break;
        }
        for (UINT outputIndex = 0;; ++outputIndex) {
            IDXGIOutput* candidate = nullptr;
            if (FAILED(adapter->EnumOutputs(outputIndex, &candidate))) {
                break;
            }
            DXGI_OUTPUT_DESC desc{};
            if (SUCCEEDED(candidate->GetDesc(&desc)) && desc.AttachedToDesktop &&
                desc.Monitor == monitor_) {
                output_ = candidate;
                break;
            }
            candidate->Release();
        }
        adapter->Release();
    }
    factory->Release();
}

/**
 * @brief Keep the platform window's input policy synchronized with its active modal child.
 * @param blocked True to disable native input.
 */
void Win32Window::UpdateNativeInputBlocked(bool blocked) {
    if (blocked) {
        CancelTextComposition();
    }
    EnableWindow(handle_, !blocked);
}

/**
 * @brief Forward the current drag press to the standard Win32 non-client move loop.
 * @return True if a native drag was started.
 */
bool Win32Window::BeginNativeMove() {
    const auto window      = handle_;
    const auto press       = press_screen_;
    const bool doubleClick = double_click_press_;
    if (!window || !pressed_ || !press) {
        return false;
    }
    if (GetCapture() == window) {
        /*
         * The capture notification retires this press. A new press may arrive in its callback.
         */
        if (!ReleaseCapture() || pressed_) {
            return false;
        }
    } else {
        pressed_ = false;
        press_screen_.reset();
    }
    if (IsClosed() || IsInputBlocked() || handle_ != window) {
        return false;
    }
    if (doubleClick) {
        static_cast<void>(PerformFrameAction(WindowFrameAction::TOGGLE_MAXIMIZE));
        return true;
    }
    SendMessageW(window, WM_NCLBUTTONDOWN, HTCAPTION, MAKELPARAM(press->x, press->y));
    return true;
}

/**
 * @brief Transfer ownership of UTF-16 clipboard storage to Win32 upon success.
 * @param text Borrowed validated text.
 * @return True when CF_UNICODETEXT is published.
 */
bool Win32Window::SetNativeClipboardText(std::u16string_view text) {
    std::u16string normalized;
    normalized.reserve(text.size());
    for (const auto unit : text) {
        /*
         * CF_UNICODETEXT represents line endings using CRLF.
         */
        if (unit == u'\n' && (normalized.empty() || normalized.back() != u'\r')) {
            normalized.push_back(u'\r');
        }
        normalized.push_back(unit);
    }
    if (normalized.size() > kClipboardTextLimit) {
        return false;
    }
    const auto memory = GlobalAlloc(GMEM_MOVEABLE, (normalized.size() + 1) * sizeof(char16_t));
    if (!memory) {
        return false;
    }
    XOS::Common::ScopeExit freeMemory([&]() noexcept { GlobalFree(memory); });
    auto*                  bytes = static_cast<char16_t*>(GlobalLock(memory));
    if (!bytes) {
        return false;
    }
    *std::copy(normalized.begin(), normalized.end(), bytes) = u'\0';
    GlobalUnlock(memory);
    if (!OpenClipboard(handle_)) {
        return false;
    }
    XOS::Common::ScopeExit close([]() noexcept { CloseClipboard(); });
    if (!EmptyClipboard() || !SetClipboardData(CF_UNICODETEXT, memory)) {
        return false;
    }
    freeMemory.Release();
    return true;
}

/**
 * @brief Read bounded, NUL-terminated CF_UNICODETEXT data from Win32.
 * @param callback Clipboard result callback.
 * @return True after delivery, including unavailable contents.
 */
bool Win32Window::RequestNativeClipboardText(ClipboardTextCallback callback) {
    std::optional<std::u16string> result;
    if (OpenClipboard(handle_)) {
        XOS::Common::ScopeExit close([]() noexcept { CloseClipboard(); });
        const auto             memory = GetClipboardData(CF_UNICODETEXT);
        if (memory) {
            const auto* bytes = static_cast<const char16_t*>(GlobalLock(memory));
            if (bytes) {
                XOS::Common::ScopeExit unlock([&]() noexcept { GlobalUnlock(memory); });
                const auto             capacity =
                    std::min(GlobalSize(memory) / sizeof(char16_t), kClipboardTextLimit + 1);
                const auto* end = std::find(bytes, bytes + capacity, u'\0');
                if (end != bytes + capacity) {
                    result.emplace(bytes, end);
                }
            }
        }
    }
    callback(std::move(result));
    return true;
}

/**
 * @brief Request the candidate position required by IMM.
 * @return Geometry and session metadata.
 */
TextInputQuery Win32Window::GetTextInputUpdateQuery() const noexcept {
    return HasNativeKeyboardFocus() ? TextInputQuery::VISIBLE_CARET : TextInputQuery::SUMMARY;
}

/**
 * @brief Refresh editor ownership before a nested loop can route text to a newly focused view.
 */
void Win32Window::SynchronizeEditorFocus() {
    /*
     * The host changes logical focus before running blur and focus listeners. Query only the
     * summary here because those listeners may dispatch another native message before the full
     * candidate-position update at the end of the focus transition.
     */
    const auto state   = QueryTextInput(TextInputQuery::SUMMARY);
    const bool enabled = state.enabled_ && HasNativeKeyboardFocus();
    if (enabled != editor_enabled_ || editor_focus_session_ != state.focus_session_) {
        UpdateNativeTextInput(state);
    }
}

/**
 * @brief Deliver each repeat as a character edit while the original session is active.
 * @param message Native character message kind.
 * @param value UTF-16 code unit or UTF-32 scalar.
 * @param flags Native message flags, including the repeat count.
 */
void Win32Window::DispatchCharacter(UINT message, WPARAM value, LPARAM flags) {
    TextInputEvent event;
    event.type_ = TextInputEvent::Type::COMMIT;
    event.text_ = character_input_.Consume(message, value);
    if (event.text_.empty()) {
        return;
    }

    auto       remaining  = std::max<WORD>(1, LOWORD(flags));
    const auto editor     = editor_focus_session_;
    const auto generation = ime_session_.GetGeneration();
    do {
        /*
         * Repeats must obey length and numeric constraints one character at a time.
         */
        if (!DispatchTextInput(event) || --remaining == 0 || IsClosed() || IsInputBlocked()) {
            return;
        }
        SynchronizeEditorFocus();
    } while (editor_enabled_ && editor_focus_session_ == editor &&
             ime_session_.GetGeneration() == generation);
}

/**
 * @brief Update the Win32 composition and candidate placement from the logical caret.
 * @param state Current input method state.
 */
void Win32Window::UpdateNativeTextInput(const TextInputState& state) {
    const bool enabled = state.enabled_ && HasNativeKeyboardFocus();
    const bool editorChanged =
        editor_enabled_ && (!enabled || editor_focus_session_ != state.focus_session_);
    editor_enabled_       = enabled;
    editor_focus_session_ = state.focus_session_;
    if (editorChanged) {
        character_input_.Reset();
        ime_session_.RetireEditor();
    }
    if (!enabled && !editorChanged) {
        return;
    }

    const auto window  = handle_;
    const auto context = ImmGetContext(window);
    if (!context) {
        return;
    }
    const XOS::Common::ScopeExit release([&]() noexcept { ImmReleaseContext(window, context); });
    if (editorChanged && !canceling_composition_) {
        /*
         * IMM may send composition messages synchronously while closing the previous editor.
         */
        canceling_composition_ = true;
        const XOS::Common::ScopeExit finish([&]() noexcept { canceling_composition_ = false; });
        ImmNotifyIME(context, NI_COMPOSITIONSTR, CPS_CANCEL, 0);
    }
    if (!editor_enabled_ || editor_focus_session_ != state.focus_session_ || handle_ != window ||
        state.height_ <= 0) {
        return;
    }

    const auto      scale  = GetFrameMetrics().scale_;
    const auto      x      = static_cast<LONG>(std::lround(state.x_ * scale));
    const auto      y      = static_cast<LONG>(std::lround(state.y_ * scale));
    const auto      bottom = static_cast<LONG>(std::lround((state.y_ + state.height_) * scale));
    COMPOSITIONFORM composition{};
    composition.dwStyle      = CFS_POINT;
    composition.ptCurrentPos = {x, y};
    ImmSetCompositionWindow(context, &composition);
    CANDIDATEFORM candidate{};
    candidate.dwStyle      = CFS_EXCLUDE;
    candidate.ptCurrentPos = {x, bottom};
    candidate.rcArea       = {x, y, x + 1, bottom};
    ImmSetCandidateWindow(context, &candidate);
}

/**
 * @brief Translate the native input method result and current preedit.
 * @param flags Windows composition data availability flags.
 * @return True to prevent duplicate insertion by the default window procedure.
 */
bool Win32Window::HandleComposition(LPARAM flags) {
    if (!editor_enabled_) {
        return false;
    }
    constexpr LPARAM kCompositionData = GCS_COMPSTR | GCS_COMPATTR | GCS_COMPCLAUSE |
                                        GCS_COMPREADSTR | GCS_COMPREADATTR | GCS_COMPREADCLAUSE |
                                        GCS_CURSORPOS | GCS_DELTASTART | GCS_RESULTSTR |
                                        GCS_RESULTCLAUSE | GCS_RESULTREADSTR | GCS_RESULTREADCLAUSE;
    if (!(flags & kCompositionData)) {
        character_input_.Reset();
        CancelTextComposition();
        return true;
    }
    const auto generation = ime_session_.GetGeneration();
    const auto context    = ImmGetContext(handle_);
    if (!context) {
        return false;
    }
    std::optional<std::u16string> result;
    std::optional<std::u16string> marked;
    LONG                          cursor = -1;
    {
        const auto                   window = handle_;
        const XOS::Common::ScopeExit release(
            [&]() noexcept { ImmReleaseContext(window, context); });
        if (flags & GCS_RESULTSTR) {
            result = GetImeString(context, GCS_RESULTSTR);
        }
        if (flags & GCS_COMPSTR) {
            marked = GetImeString(context, GCS_COMPSTR);
        }
        if (flags & (GCS_COMPSTR | GCS_CURSORPOS)) {
            cursor = ImmGetCompositionStringW(context, GCS_CURSORPOS, nullptr, 0);
        }
    }
    if (!editor_enabled_ || generation != ime_session_.GetGeneration()) {
        return true;
    }
    if ((result && !result->empty()) || marked || cursor >= 0) {
        character_input_.Reset();
        ime_session_.ObserveText();
    }

    /*
     * A missing or empty result must never replace the user's selected text.
     */
    if (result && !result->empty()) {
        TextInputEvent event;
        event.type_ = TextInputEvent::Type::COMMIT;
        event.text_ = std::move(*result);
        DispatchTextInput(event);
    }

    /*
     * Committing can run a change listener that focuses another editor.
     */
    if (editor_enabled_ && generation == ime_session_.GetGeneration() && (marked || cursor >= 0)) {
        TextInputEvent event;
        event.type_ = marked ? TextInputEvent::Type::MARK : TextInputEvent::Type::MARK_SELECTION;
        if (marked) {
            event.text_ = std::move(*marked);
        }
        event.mark_start_ = event.mark_end_ =
            cursor < 0 ? event.text_.size() : static_cast<std::size_t>(cursor);
        DispatchTextInput(event);
    }
    return true;
}

/**
 * @brief Set the Unicode title.
 * @param title Borrowed UTF-8 title.
 */
void Win32Window::SetNativeTitle(std::string_view title) {
    SetWindowTextW(handle_, ToWide(title).c_str());
}

/**
 * @brief Query the current zoom state of the native window.
 * @return True while the window is maximized.
 */
bool Win32Window::IsWindowMaximized() const noexcept {
    return handle_ && IsZoomed(handle_);
}

/**
 * @brief Borrow the presentation handle and current output from the exclusive window.
 * @return Native descriptor valid while the window is open, or an empty descriptor.
 */
NativeDrawable Win32Window::GetExternalDrawable() const noexcept {
    if (IsClosed() || !handle_ || GetRequestedRenderMode() != RenderMode::EXTERNAL) {
        return {};
    }
    POINT      origin{};
    const bool located = ClientToScreen(handle_, &origin);
    return {
        .kind_      = NativeDrawable::Kind::WINDOWS_HWND,
        .handle_    = handle_,
        .screen_id_ = reinterpret_cast<std::uintptr_t>(monitor_),
        .position_ =
            located ? std::optional{std::pair<int, int>{origin.x, origin.y}} : std::nullopt};
}

/**
 * @brief Request a borderless client extent in logical units.
 * @param width Requested width in points.
 * @param height Requested height in points.
 * @return True when the native resize request was accepted.
 */
bool Win32Window::SetClientSize(int width, int height) {
    if (IsClosed() || width < 1 || height < 1 || width > 16384 || height > 16384) {
        return false;
    }
    const auto dpi = LayoutDpi();
    RECT       bounds{0, 0, MulDiv(width, dpi, 96), MulDiv(height, dpi, 96)};

    /*
     * SetWindowPos during WM_NCCALCSIZE would be overwritten by the outer
     * placement. Drop the stale drawing and replay the latest request in paint.
     */
    if (preparing_resize_) {
        if (deferred_client_size_ || bounds.right != resize_frame_.metrics_.pixel_width_ ||
            bounds.bottom != resize_frame_.metrics_.pixel_height_) {
            deferred_client_size_ = SIZE{width, height};
            RequestGeometryFrame();
        }
        return true;
    }
    if (!borderless_ && !AdjustWindowRectExForDpi(
                            &bounds,
                            GetWindowLongW(handle_, GWL_STYLE),
                            FALSE,
                            GetWindowLongW(handle_, GWL_EXSTYLE),
                            dpi)) {
        return false;
    }
    return SetWindowPos(
               handle_,
               nullptr,
               0,
               0,
               bounds.right - bounds.left,
               bounds.bottom - bounds.top,
               SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE) != FALSE;
}

/**
 * @brief Apply a window anchor using the platform work area.
 * @param anchor Reference point or element for positioning.
 * @return True if the operation succeeds.
 */
bool Win32Window::PlaceNative(WindowAnchor anchor) {
    MONITORINFO monitor{sizeof(MONITORINFO)};
    RECT        outer{};
    if (!handle_ || IsZoomed(handle_) || IsIconic(handle_) || !GetWindowRect(handle_, &outer) ||
        !GetMonitorInfoW(MonitorFromWindow(handle_, MONITOR_DEFAULTTONEAREST), &monitor)) {
        return false;
    }
    const auto& work = monitor.rcWork;
    const auto  rect = Detail::AnchorFrame(
        anchor,
        SkIRect::MakeLTRB(work.left, work.top, work.right, work.bottom),
        outer.right - outer.left,
        outer.bottom - outer.top);
    if (rect.isEmpty() || !SetWindowPos(
                              handle_,
                              nullptr,
                              rect.left(),
                              rect.top(),
                              rect.width(),
                              rect.height(),
                              SWP_NOACTIVATE | SWP_NOZORDER | SWP_NOOWNERZORDER)) {
        return false;
    }
    return GetWindowRect(handle_, &outer) && outer.left == rect.left() && outer.top == rect.top() &&
           outer.right == rect.right() && outer.bottom == rect.bottom();
}

/**
 * @brief Position the top-left corner in this backend's desktop coordinate system.
 * @param x Left edge in desktop units.
 * @param y Top edge in desktop units.
 * @return True when the native shell accepts the requested origin.
 */
bool Win32Window::SetDesktopPosition(int x, int y) {
    return !IsClosed() &&
           SetWindowPos(handle_, nullptr, x, y, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE) !=
               FALSE;
}

/**
 * @brief Read the current client area in desktop coordinates.
 * @return Client rectangle in desktop coordinates.
 */
std::optional<SkRect> Win32Window::GetDesktopClientBounds() const {
    POINT origin{};
    RECT  rect{};
    if (IsClosed() || !handle_ || IsIconic(handle_) || !IsWindowVisible(handle_) ||
        !ClientToScreen(handle_, &origin) || !GetClientRect(handle_, &rect)) {
        return std::nullopt;
    }
    return SkRect::MakeXYWH(origin.x, origin.y, rect.right, rect.bottom);
}

/**
 * @brief Read the drawable settings cached by the window procedure.
 * @return Current drawable metrics.
 */
WindowMetrics Win32Window::GetNativeMetrics() const noexcept {
    return metrics_;
}

/**
 * @brief Synchronize the next draw with the active DXGI output.
 * @return True when a native wait was submitted.
 */
bool Win32Window::ArmVSync() {
    if (!output_) {
        return false;
    }
    if (!vertical_blank_) {
        vertical_blank_ = std::make_unique<VerticalBlank>(handle_);
    }
    vertical_blank_->Request(output_, ++display_generation_);
    return true;
}

/**
 * @brief Query the native display clock for this drawable.
 * @return True while a native subscription is supported.
 */
bool Win32Window::HasNativeVSync() const noexcept {
    return output_ != nullptr;
}

/**
 * @brief Invalidate the client so Windows owns paint dispatch and clipping.
 */
void Win32Window::ScheduleNativePaint() noexcept {
    /*
     * An animation tick has already waited for the display and the application work
     * dispatch. Don't queue it behind another batch of messages before WM_PAINT.
     * Keep ordinary invalidations asynchronous and never nest into an existing paint.
     */
    const bool animate = HasPendingDisplayPaint() && !resize_pending_ && !paint_dc_ &&
                         IsWindowVisible(handle_) && !IsIconic(handle_);
    if (gpu_ || animate) {
        /*
         * A GPU child can cover the entire host update region.
         */
        const UINT flags = RDW_INVALIDATE | RDW_NOCHILDREN | (gpu_ ? RDW_INTERNALPAINT : 0) |
                           (animate ? RDW_UPDATENOW : 0);
        RedrawWindow(handle_, nullptr, nullptr, flags);
    } else {
        InvalidateRect(handle_, nullptr, FALSE);
    }
}

/**
 * @brief Allocate the backing and wrap layered pixels directly in Skia.
 * @param width Client width in physical pixels.
 * @param height Client height in physical pixels.
 * @return The backing surface, or empty on allocation failure.
 */
sk_sp<SkSurface> Win32Window::CreateSurface(int width, int height) {
    if (!IsPerPixelTransparent()) {
        return Window::CreateSurface(width, height);
    }
    auto backing = sk_make_sp<LayeredSurface>(width, height);
    if (!backing->GetPixels()) {
        layered_surface_.reset();
        return nullptr;
    }
    const auto info = SkImageInfo::Make(
        width, height, kBGRA_8888_SkColorType, kPremul_SkAlphaType, SkColorSpace::MakeSRGB());
    auto surface = SkSurfaces::WrapPixels(
        info,
        backing->GetPixels(),
        info.minRowBytes(),
        [](void*, void* context) { static_cast<LayeredSurface*>(context)->unref(); },
        backing.get());
    if (surface) {
        backing->ref();
        layered_surface_ = std::move(backing);
    } else {
        layered_surface_.reset();
    }
    return surface;
}

/**
 * @brief Restore per-pixel bitmap presentation after the GPU candidates are exhausted.
 */
void Win32Window::RestoreLayeredBitmap() noexcept {
    if (handle_) {
        const auto style = GetWindowLongPtrW(handle_, GWL_EXSTYLE);
        SetWindowLongPtrW(
            handle_, GWL_EXSTYLE, (style & ~WS_EX_NOREDIRECTIONBITMAP) | WS_EX_LAYERED);

        /*
         * Apply the cached window style before UpdateLayeredWindowIndirect receives a bitmap.
         */
        SetWindowPos(
            handle_,
            nullptr,
            0,
            0,
            0,
            0,
            SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED);
        RetryGeometryFrame();
    }
}

/**
 * @brief Inspect compositor state on the window thread.
 * @return True when an outgoing resize visual is still attached.
 */
bool Win32Window::HasResizeBacking() const noexcept {
    return gpu_ && gpu_->HasResizeBacking();
}

/**
 * @brief Check for a retained presentation allocation on the UI thread.
 * @return True when the active renderer can trim its flip buffers.
 */
bool Win32Window::HasPresentationBuffers() const noexcept {
    return gpu_ && gpu_->HasPresentationBuffers();
}

/**
 * @brief Sample process usage only when requested by diagnostics.
 * @return Local GPU memory in bytes, or no sample on unsupported backends.
 */
std::optional<std::uint64_t> Win32Window::GetLocalVideoMemoryBytes() const noexcept {
    return gpu_ ? gpu_->GetLocalVideoMemoryBytes() : std::nullopt;
}

/**
 * @brief Acquire the frame backing requested during window creation.
 * @param metrics Current drawable dimensions.
 * @return GPU target or CPU bitmap in the configured mode.
 */
sk_sp<SkSurface> Win32Window::AcquireFrameSurface(WindowMetrics metrics) {
    if (!gpu_ && next_gpu_backend_ != Win32GpuBackend::NONE) {
        gpu_ = CreateWin32GpuRenderer(handle_, IsPerPixelTransparent(), next_gpu_backend_);
        if (!gpu_ && layered_) {
            RestoreLayeredBitmap();
            return nullptr;
        }
    }
    if (gpu_) {
        if (gpu_->IsValid()) {
            auto surface = gpu_->Acquire(metrics);
            if (!surface && gpu_->IsValid()) {
                RequestFrame();
            }
            return surface;
        }
        return nullptr;
    }
    return Window::AcquireFrameSurface(metrics);
}

/**
 * @brief Present a GPU frame or pass raster pixels to the native bitmap transport.
 * @param surface Completed Skia frame.
 * @return True when the native transport accepted the frame.
 */
bool Win32Window::PresentFrameSurface(SkSurface& surface) {
    /*
     * A nested message can change the client before WM_SIZE, even on the first
     * snap, restore or programmatic resize outside the modal sizing loop.
     */
    RECT client{};
    if (!handle_ || !GetClientRect(handle_, &client)) {
        return false;
    }
    const auto dpi = GetDpiForWindow(handle_);
    if (IsIconic(handle_) || surface.width() != client.right || surface.height() != client.bottom ||
        (dpi && metrics_.scale_ != dpi / 96.f)) {
        UpdateMetrics();

        /*
         * A live DPI query can lag the in-flight notification. Keep the replacement
         * pending even if the proposed client is already in our metrics cache.
         */
        if (pending_dpi_ && dpi && pending_dpi_ != dpi && !IsIconic(handle_)) {
            RetryGeometryFrame();
        }
        return false;
    }
    if (const auto drawable = gpu_ ? gpu_->GetNativeDrawable() : nullptr) {
        RECT child{};
        if (!GetClientRect(drawable, &child) || child.right != client.right ||
            child.bottom != client.bottom) {
            RetryGeometryFrame();
            return false;
        }
    }
    if (frame_) {
        const float radius     = frame_->Radius(metrics_.scale_);
        const auto  appearance = GetAppearance();
        frame_->Finish(
            surface,
            radius,
            metrics_.scale_,
            IsModal() && !appearance.dark_ && !appearance.increased_contrast_);
#if defined(NXR_UI_WEBVIEW2)
        if (composition_) {
            composition_->ClipFrame(surface.width(), surface.height(), radius);
        }
#endif
    }

    /*
     * The DXGI worker can wait concurrently with the upload or GPU submit.
     * Only overlap a requested animation, never an idle expose or clock-only callback.
     */
    if (HasPendingDisplayPaint()) {
        ArmPendingVSync();
    }
    const auto revision  = GetPlacementRevision();
    const bool submitted = gpu_ ? gpu_->Present(surface) : Window::PresentFrameSurface(surface);
    if (submitted && revision == GetPlacementRevision()) {
        resize_pending_ = false;
        if (first_frame_pending_ && !IsClosed()) {
            /*
             * Rasterize the strips while the body is still cloaked. Keep the two
             * visibility changes adjacent, with no bitmap work between them.
             */
            const bool shadowReady = frame_ && frame_->PrepareShadow();
            if (startup_cloaked_) {
                const BOOL cloak = FALSE;
                if (FAILED(DwmSetWindowAttribute(handle_, DWMWA_CLOAK, &cloak, sizeof(cloak)))) {
                    RequestFrame();
                    return false;
                }
                startup_cloaked_ = false;
            }
            first_frame_pending_ = false;
            if (shadowReady) {
                frame_->ShowShadow();
            }
        }
    } else if (!submitted && (!gpu_ || gpu_->IsValid())) {
        RequestFrame();
    }
    return submitted && revision == GetPlacementRevision();
}

/**
 * @brief Restore the previous graphics context after native bitmap submission.
 */
void Win32Window::FinishFrameSurface() noexcept {
    if (gpu_) {
        gpu_->Finish();
        if (!gpu_->IsValid()) {
            /*
             * Retire the child before the next WM_PAINT acquires a newly clipped native DC.
             */
            gpu_.reset();
            gpu_drawable_exposed_ = false;
            if (!IsClosed()) {
                if (layered_ && next_gpu_backend_ == Win32GpuBackend::NONE) {
                    RestoreLayeredBitmap();
                } else {
                    RetryGeometryFrame();
                }
            }
        }
    }
}

/**
 * @brief Compose layered pixels or upload an opaque frame via GDI.
 * @param pixels Borrowed Skia pixels.
 * @return True after the native API accepted the frame.
 */
bool Win32Window::Present(const SkPixmap& pixels) {
    if (layered_) {
        if (!layered_surface_ || pixels.addr() != layered_surface_->GetPixels()) {
            return false;
        }
        const auto& clip = PaintBounds();
        const RECT  damage{clip.left(), clip.top(), clip.right(), clip.bottom()};
        const bool  partial =
            !clip.isEmpty() && clip != SkIRect::MakeWH(pixels.width(), pixels.height());
        return layered_surface_->Present(handle_, partial ? &damage : nullptr);
    }
    if (GetBackdrop() != WindowBackdrop::NONE) {
        return layered_surface_ && pixels.addr() == layered_surface_->GetPixels() &&
               layered_surface_->Blit(paint_dc_);
    }
    if (pixels.rowBytes() != static_cast<std::size_t>(pixels.width()) * 4) {
        return false;
    }
    if (!paint_dc_) {
        return false;
    }
    BITMAPINFO bitmap{};
    bitmap.bmiHeader.biSize        = sizeof(BITMAPINFOHEADER);
    bitmap.bmiHeader.biWidth       = pixels.width();
    bitmap.bmiHeader.biHeight      = -pixels.height();
    bitmap.bmiHeader.biPlanes      = 1;
    bitmap.bmiHeader.biBitCount    = 32;
    bitmap.bmiHeader.biCompression = BI_RGB;
    const auto rows                = StretchDIBits(
        paint_dc_,
        0,
        0,
        pixels.width(),
        pixels.height(),
        0,
        0,
        pixels.width(),
        pixels.height(),
        pixels.addr(),
        &bitmap,
        DIB_RGB_COLORS,
        SRCCOPY);
    return rows != 0 && rows != static_cast<int>(GDI_ERROR);
}

/**
 * @brief Destroy the Win32 window on its owning thread.
 */
void Win32Window::DestroyNative() noexcept {
    if (handle_ && std::exchange(trim_after_, 0)) {
        KillTimer(handle_, kMinimizedBufferTimer);
    }
    resize_frame_.surface_.reset();
    frame_.reset();
    file_drop_.reset();
    accessibility_.reset();
    gpu_.reset();
    composition_.reset();
    ReleaseNativeCursor();
    layered_surface_.reset();
    vertical_blank_.reset();
    UpdateOutput(nullptr);
    if (handle_) {
        DestroyWindow(handle_);
    }
}

/**
 * @brief Raise a native focus notification once the provider has been requested.
 */
void Win32Window::OnAccessibilityFocusChanged() {
    if (accessibility_) {
        accessibility_->NotifyFocusChanged();
    }
}

/**
 * @brief Announce a committed semantic update if the provider was requested.
 */
void Win32Window::OnAccessibilityTreeChanged() noexcept {
    if (accessibility_) {
        accessibility_->NotifyTreeChanged();
    }
}

/**
 * @brief Execute a caption operation while leaving activation and sizing to Win32.
 * @param action Requested frame operation.
 * @return True when invoked on a live HWND.
 */
bool Win32Window::PerformNativeFrameAction(WindowFrameAction action) {
    if (!handle_) {
        return false;
    }
    const auto show = [&](int command) {
        if (!IsFocusable()) {
            return ShowPassiveWindow(handle_, command);
        }
        ShowWindow(handle_, command);
        return true;
    };
    switch (action) {
    case WindowFrameAction::ACTIVATE:
        ShowWindow(handle_, IsIconic(handle_) ? SW_RESTORE : SW_SHOW);
        return SetForegroundWindow(handle_) != FALSE;
    case WindowFrameAction::HIDE: ShowWindow(handle_, SW_HIDE); return !IsWindowVisible(handle_);
    case WindowFrameAction::TOGGLE_MAXIMIZE:
        return show(IsZoomed(handle_) ? SW_RESTORE : SW_MAXIMIZE);
    case WindowFrameAction::MINIMIZE: return show(SW_MINIMIZE);
    case WindowFrameAction::MAXIMIZE: return show(SW_MAXIMIZE);
    case WindowFrameAction::RESTORE:  return show(SW_RESTORE);
    case WindowFrameAction::BRING_TO_TOP:
        return SetWindowPos(
                   handle_,
                   HWND_TOP,
                   0,
                   0,
                   0,
                   0,
                   SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_NOOWNERZORDER) != FALSE;
    case WindowFrameAction::CLOSE: return false;
    }
    return false;
}

/**
 * @brief Change the HWND's persistent stacking layer without moving or activating it.
 * @param enabled True to add the window to the topmost band.
 * @return True when Win32 reports success.
 */
bool Win32Window::SetNativeAlwaysOnTop(bool enabled) {
    return handle_ && SetWindowPos(
                          handle_,
                          enabled ? HWND_TOPMOST : HWND_NOTOPMOST,
                          0,
                          0,
                          0,
                          0,
                          SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_NOOWNERZORDER) != FALSE;
}

}
