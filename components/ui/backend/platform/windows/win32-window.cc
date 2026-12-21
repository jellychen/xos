/**
 * @file win32-window.cc
 * @brief Implements Win32 window messages, DPI and GDI presentation.
 */

#include "win32-window.h"

#include "backend/key-event.h"

#include "layered-surface.h"
#include "vertical-blank.h"
#include "win32-accessibility.h"
#include "win32-file-drop.h"
#include "win32-gpu-renderer.h"

#include "backend/pointer-event.h"
#include "backend/text-input-event.h"
#include "backend/text-input-state.h"
#include "backend/window-options.h"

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

namespace XOS::UI::Detail {
namespace {

/**
 * @brief Window class registered in the current Win32 module.
 */
constexpr wchar_t kWindowClass[] = L"NXR.DesktopWindow";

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
 * @return Desktop preferences for Skia controls and DWM chrome.
 */
WindowAppearance ReadWindowsAppearance() noexcept {
    constexpr wchar_t kPersonalize[] = L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize";
    constexpr wchar_t kAppsUseLightTheme[] = L"AppsUseLightTheme";
    DWORD light = 1;
    DWORD bytes = sizeof(light);
    const bool dark = RegGetValueW(
        HKEY_CURRENT_USER, kPersonalize, kAppsUseLightTheme, RRF_RT_REG_DWORD,
        nullptr, &light, &bytes) == ERROR_SUCCESS && light == 0;
    HIGHCONTRASTW contrast{};
    contrast.cbSize = sizeof(contrast);
    const bool highContrast =
        SystemParametersInfoW(SPI_GETHIGHCONTRAST, sizeof(contrast), &contrast, 0) &&
        (contrast.dwFlags & HCF_HIGHCONTRASTON);
    DWORD tint = 0;
    BOOL opaque = FALSE;
    const auto accent = !highContrast && SUCCEEDED(DwmGetColorizationColor(&tint, &opaque))
                            ? SkColorSetA(tint, 255) : ReadSystemColor(COLOR_HIGHLIGHT);
    const auto background = ReadSystemColor(COLOR_WINDOW);
    WindowAppearance appearance;
    appearance.dark_ = highContrast
        ? SkColorGetR(background) + SkColorGetG(background) + SkColorGetB(background) < 3 * 128
        : dark;
    appearance.increased_contrast_ = highContrast;
    appearance.accent_ = accent;
    if (!highContrast) {
        appearance.window_background_ = dark ? 0xFF202020 : ReadSystemColor(COLOR_3DFACE);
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
    // Use the documented attribute values even when building with an SDK older than 22621.
    constexpr DWORD kSystemBackdrop = 38;
    constexpr DWORD kRedirectionBitmapAlpha = 39;
    constexpr DWORD kNone = 1;
    constexpr DWORD kMainWindow = 2;
    constexpr DWORD kTransientWindow = 3;
    constexpr DWORD kTabbedWindow = 4;
    DWORD material = kMainWindow;
    if (backdrop == WindowBackdrop::TRANSIENT) {
        material = kTransientWindow;
    } else if (backdrop == WindowBackdrop::SIDEBAR || backdrop == WindowBackdrop::TABBED) {
        material = kTabbedWindow;
    }
    if (FAILED(DwmSetWindowAttribute(window, kSystemBackdrop, &material, sizeof(material)))) {
        return false;
    }
    const MARGINS glass{-1, -1, -1, -1};
    if (SUCCEEDED(DwmExtendFrameIntoClientArea(window, &glass))) {
        // Windows 11 24H2 can explicitly opt the redirection bitmap into premultiplied alpha.
        const BOOL alpha = TRUE;
        DwmSetWindowAttribute(window, kRedirectionBitmapAlpha, &alpha, sizeof(alpha));
        return true;
    }
    DwmSetWindowAttribute(window, kSystemBackdrop, &kNone, sizeof(kNone));
    return false;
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
    // AltGr can report both Ctrl and Alt while producing a printable character.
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
 * @param mode Window's requested drawing mode.
 * @return Initial GPU fallback cursor, or END for software drawing.
 */
Win32GpuBackend InitialGpuBackend(RenderMode mode) noexcept {
    if (mode != RenderMode::GPU) {
        return Win32GpuBackend::END;
    }
#if defined(NXR_UI_D3D12_ONLY)
    return Win32GpuBackend::D3D;
#else
    return Win32GpuBackend::ANGLE_VULKAN;
#endif
}

}

/**
 * @brief Register the procedure and create an initially visible HWND.
 * @param options Initial window properties.
 */
Win32Window::Win32Window(const WindowOptions& options)
    : Window(options),
      borderless_(options.borderless_ || options.layered_),
      layered_(options.layered_),
      next_gpu_backend_(InitialGpuBackend(options.render_mode_)),
      resizable_(options.resizable_),
      draggable_window_(options.draggable_),
      min_size_{options.min_width_, options.min_height_},
      max_size_{options.max_width_, options.max_height_} {
    const bool useGpu = next_gpu_backend_ != Win32GpuBackend::END;
    wheel_settings_.Refresh();
    SetNativeKeyboardFocus(false);
    SetNativeCursor(GetCursor());
    const auto instance = GetModuleHandleW(nullptr);
    WNDCLASSW  windowClass{};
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
        style &= ~(WS_THICKFRAME | WS_MAXIMIZEBOX);
    }
    const auto owner    = std::dynamic_pointer_cast<Win32Window>(options.owner_);
    DWORD      extended = options.tool_window_    ? WS_EX_TOOLWINDOW
                          : borderless_ && !owner ? WS_EX_APPWINDOW
                                                  : 0;
    if (layered_) {
        extended |= (useGpu || options.render_mode_ == RenderMode::EXTERNAL)
                        ? WS_EX_NOREDIRECTIONBITMAP
                        : WS_EX_LAYERED;
    }
    if (options.always_on_top_) {
        extended |= WS_EX_TOPMOST;
    }
    if (options.popup_placement_) {
        extended |= WS_EX_NOACTIVATE;
    }
    const UINT dpi = owner ? GetDpiForWindow(owner->handle_) : GetDpiForSystem();
    RECT       size{0, 0, MulDiv(options.width_, dpi, 96), MulDiv(options.height_, dpi, 96)};
    if (!borderless_) {
        AdjustWindowRectExForDpi(&size, style, FALSE, extended, dpi);
    }
    auto width = size.right - size.left;
    auto height = size.bottom - size.top;
    int x = CW_USEDEFAULT;
    int y = CW_USEDEFAULT;
    if (options.modal_ && owner) {
        RECT ownerBounds{};
        MONITORINFO monitor{};
        monitor.cbSize = sizeof(monitor);
        if (GetWindowRect(owner->handle_, &ownerBounds) &&
            GetMonitorInfoW(MonitorFromWindow(owner->handle_, MONITOR_DEFAULTTONEAREST), &monitor)) {
            const auto& work = monitor.rcWork;
            if (options.resizable_) {
                RECT minimum{0, 0, MulDiv(options.min_width_, dpi, 96),
                             MulDiv(options.min_height_, dpi, 96)};
                if (!borderless_) {
                    AdjustWindowRectExForDpi(&minimum, style, FALSE, extended, dpi);
                }
                const auto margin = MulDiv(16, dpi, 96);
                const auto maxWidth = std::max(minimum.right - minimum.left,
                                               work.right - work.left - margin);
                const auto maxHeight = std::max(minimum.bottom - minimum.top,
                                                work.bottom - work.top - margin);
                width = std::min(width, maxWidth);
                height = std::min(height, maxHeight);
            }
            x = std::clamp(
                ownerBounds.left + (ownerBounds.right - ownerBounds.left - width) / 2,
                work.left, std::max(work.left, work.right - width));
            y = std::clamp(
                ownerBounds.top + (ownerBounds.bottom - ownerBounds.top - height) / 2,
                work.top, std::max(work.top, work.bottom - height));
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
        file_drop_ = std::make_unique<Win32FileDrop>(handle, *this);
        if (!layered_ && !options.popup_placement_ && options.backdrop_ != WindowBackdrop::NONE &&
            InstallBackdrop(handle, options.backdrop_)) {
            SetNativeBackdrop(options.backdrop_, WindowBackdropProvider::DWM);
        }
        if (useGpu) {
            gpu_ = CreateWin32GpuRenderer(handle, IsPerPixelTransparent(), next_gpu_backend_);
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
            ShowWindow(handle, SW_SHOWNOACTIVATE);
        } else {
            ShowWindow(handle, SW_SHOW);
        }
        UpdateMetrics();
    }
}

/**
 * @brief Keep the native nonclient area and the Skia client in the same color scheme.
 */
void Win32Window::RefreshAppearance() noexcept {
    auto appearance = ReadWindowsAppearance();
    appearance.reduced_motion_ = PrefersReducedMotion();
    const auto previous = GetAppearance();
    if (!borderless_ &&
        (appearance.dark_ != previous.dark_ ||
         appearance.increased_contrast_ != previous.increased_contrast_)) {
        constexpr DWORD kUseImmersiveDarkMode = 20;
        const BOOL dark = appearance.dark_ && !appearance.increased_contrast_;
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
    const auto  dpi    = GetDpiForWindow(parent->handle_);
    const float scale  = (dpi ? dpi : GetDpiForSystem()) / 96.f;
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
        // Native dispatch can enter a nested loop that closes this window.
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
                SignalVSync({}, {}, vertical_blank_->GetDeliveryTime(wParam));
            } else {
                std::exchange(output_, nullptr)->Release();
                DiscardNativeVSync();
            }
        }
        return 0;
    case WM_GETMINMAXINFO: {
        const auto result   = DefWindowProcW(handle_, message, wParam, lParam);
        auto&      bounds   = *reinterpret_cast<MINMAXINFO*>(lParam);
        auto       dpi      = GetDpiForWindow(handle_);
        dpi                 = dpi ? dpi : GetDpiForSystem();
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
    case WM_SYSCOMMAND:
        if (IsInputBlocked() ||
            (!draggable_window_ && (wParam & 0xfff0u) == SC_MOVE) ||
            (!resizable_ && (wParam & 0xfff0u) == SC_SIZE)) {
            return 0;
        }
        break;
    case WM_NCCALCSIZE:
        if (borderless_) {
            // Keep the full rectangle available to Skia even when WS_THICKFRAME enables resizing.
            return 0;
        }
        break;
    case WM_NCHITTEST:
        if (borderless_) {
            if (!resizable_ || IsZoomed(handle_)) {
                return HTCLIENT;
            }
            RECT bounds{};
            if (!GetWindowRect(handle_, &bounds)) {
                return HTCLIENT;
            }
            const auto dpi   = GetDpiForWindow(handle_);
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
        // IMM can activate its context before the HWND receives WM_SETFOCUS.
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
    case WM_KEYDOWN: {
        character_input_.Reset();
        if (editor_enabled_ && wParam == VK_PROCESSKEY) {
            ime_session_.OnImeKey();
        }
        const bool shift = (GetKeyState(VK_SHIFT) & 0x8000) != 0;
        const bool control = (GetKeyState(VK_CONTROL) & 0x8000) != 0;
        if (control && wParam >= 'A' && wParam <= 'Z' && DispatchKeyInput({
                .code_ = static_cast<std::uint32_t>((lParam >> 16) & 0xff),
                .symbol_ = static_cast<std::uint32_t>(wParam),
                .pressed_ = true,
                .shift_ = shift,
                .control_ = true,
                .alt_ = (GetKeyState(VK_MENU) & 0x8000) != 0})) {
            return 0;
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
        // This is a Unicode HWND. Interpret IMM's character as the UTF-16 unit it supplies.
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
    case kWin32GpuDrawableExposed:
        if (wParam && gpu_ && gpu_->GetNativeDrawable() == reinterpret_cast<HWND>(wParam) &&
            !gpu_drawable_exposed_) {
            gpu_drawable_exposed_ = true;
            RedrawWindow(handle_, nullptr, nullptr, RDW_INTERNALPAINT | RDW_NOCHILDREN);
        }
        return 0;
    case WM_PAINT: {
        const auto              window = handle_;
        PAINTSTRUCT             paint{};
        const auto              previousDc = std::exchange(paint_dc_, BeginPaint(window, &paint));
        const XOS::Common::ScopeExit endPaint([&]() noexcept {
            paint_dc_ = previousDc;
            EndPaint(window, &paint);
        });
        // A clipped host can have an empty paint rectangle even when the child needs pixels.
        const bool exposed = std::exchange(gpu_drawable_exposed_, false) ||
            (!layered_ && !IsRectEmpty(&paint.rcPaint));
        PaintFromNativeCallback(exposed);
        return 0;
    }
    case WM_DPICHANGED: {
        const auto& bounds = *reinterpret_cast<const RECT*>(lParam);
        SetWindowPos(
            handle_,
            nullptr,
            bounds.left,
            bounds.top,
            bounds.right - bounds.left,
            bounds.bottom - bounds.top,
            SWP_NOZORDER | SWP_NOACTIVATE);
        UpdateMetrics();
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
        RefreshAppearance();
        break;
    case WM_THEMECHANGED:
    case WM_SYSCOLORCHANGE:
    case WM_DWMCOLORIZATIONCOLORCHANGED:
        RefreshAppearance();
        break;
    case WM_MOVE:
        NotifyDesktopPlacementChanged();
        // UpdateMetrics handles any accompanying resize, DPI or monitor change.
        if (NeedsPaintOnWindowMove()) {
            RequestFrame();
        }
        UpdateMetrics();
        break;
    case WM_SIZING:
        // The system move loop also covers caption moves and snap animations.
        // Only an edge sizing notification opts into synchronous modal paints.
        sizing_ = true;
        break;
    case WM_EXITSIZEMOVE:
        if (!std::exchange(sizing_, false)) {
            break;
        }
        UpdateMetrics();
        if (resize_pending_ && !IsClosed() && !IsIconic(handle_)) {
            // The last GPU acquisition may have missed the modal loop's final WM_PAINT.
            RetryGeometryFrame();
            ScheduleNativePaint();
            if (!paint_dc_) {
                RedrawWindow(handle_, nullptr, nullptr, RDW_UPDATENOW | RDW_NOCHILDREN);
            }
        }
        return 0;
    case WM_SIZE:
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
        // Moving focus into a browser child keeps the window's active mouse gesture.
        if (IsChild(handle_, reinterpret_cast<HWND>(wParam))) {
            break;
        }
        [[fallthrough]];
    case WM_CAPTURECHANGED:
    case WM_CANCELMODE:
        if (pressed_) {
            pressed_ = false;
            press_screen_.reset();
            if (GetCapture() == handle_) {
                ReleaseCapture();
            }
            DispatchPointer({PointerEvent::Type::CANCEL});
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
    case WM_CONTEXTMENU: {
        POINT point{GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)};
        if (lParam != -1 && ScreenToClient(handle_, &point)) {
            DispatchPointer({PointerEvent::Type::CONTEXT_MENU, point.x / metrics_.scale_,
                             point.y / metrics_.scale_});
            return 0;
        }
        break;
    }
    case WM_LBUTTONDOWN:
    case WM_LBUTTONUP:
    case WM_MOUSEMOVE:   {
        if (!pointer_tracking_ && message == WM_MOUSEMOVE) {
            TRACKMOUSEEVENT track{sizeof(TRACKMOUSEEVENT), TME_LEAVE, handle_, 0};
            pointer_tracking_ = TrackMouseEvent(&track);
        }
        const POINT  point{GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)};
        PointerEvent event{
            PointerEvent::Type::MOVE, point.x / metrics_.scale_, point.y / metrics_.scale_};
        event.extend_selection_ = (wParam & MK_SHIFT) != 0;
        event.toggle_selection_ = (wParam & MK_CONTROL) != 0;
        if (message == WM_LBUTTONDOWN) {
            if (IsClosed() || IsInputBlocked()) {
                return 0;
            }
            const auto window         = handle_;
            auto       screen         = point;
            const bool hasScreenPoint = ClientToScreen(window, &screen);
            if (IsChild(window, GetFocus())) {
                SetFocus(window);
            }
            // Focus and capture changes can run application callbacks synchronously.
            if (IsClosed() || IsInputBlocked() || handle_ != window) {
                return 0;
            }
            pressed_ = true;
            press_screen_ = hasScreenPoint ? std::optional(screen) : std::nullopt;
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
 * @brief Cache DPI and active monitor mode whenever Win32 reports a change.
 * @param displayChanged True when the current monitor's display configuration changed.
 */
void Win32Window::UpdateMetrics(bool displayChanged) noexcept {
    RECT rect{};
    GetClientRect(handle_, &rect);
    const auto previous    = metrics_;
    const auto dpi         = GetDpiForWindow(handle_);
    const bool iconic      = IsIconic(handle_) != FALSE;
    metrics_.pixel_width_  = iconic ? 0 : rect.right - rect.left;
    metrics_.pixel_height_ = iconic ? 0 : rect.bottom - rect.top;
    metrics_.scale_        = dpi ? dpi / 96.f : 1.f;
    const auto handle      = MonitorFromWindow(handle_, MONITOR_DEFAULTTONEAREST);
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
                // Match the host before its next paint, preserving child visibility and stacking.
                SetWindowPos(
                    drawable,
                    nullptr,
                    0,
                    0,
                    metrics_.pixel_width_,
                    metrics_.pixel_height_,
                    SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_NOCOPYBITS);
            }
            if (!paint_dc_ && resize_pending_ && (sizing_ || IsWindowVisible(handle_))) {
                // Maximize, restore, Snap and DPI changes also need the new frame before
                // returning to Windows, even when a GPU child clips the host update region.
                RedrawWindow(handle_, nullptr, nullptr,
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
    const auto window = handle_;
    const auto press  = press_screen_;
    if (!window || !pressed_ || !press) {
        return false;
    }
    if (GetCapture() == window) {
        // The capture notification retires this press. A new press may arrive in its callback.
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
        // CF_UNICODETEXT represents line endings using CRLF.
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
    auto*             bytes = static_cast<char16_t*>(GlobalLock(memory));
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
        const auto        memory = GetClipboardData(CF_UNICODETEXT);
        if (memory) {
            const auto* bytes = static_cast<const char16_t*>(GlobalLock(memory));
            if (bytes) {
                XOS::Common::ScopeExit unlock([&]() noexcept { GlobalUnlock(memory); });
                const auto        capacity =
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
    // The host changes logical focus before running blur and focus listeners. Query only the
    // summary here because those listeners may dispatch another native message before the full
    // candidate-position update at the end of the focus transition.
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
        // Repeats must obey length and numeric constraints one character at a time.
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
        // IMM may send composition messages synchronously while closing the previous editor.
        canceling_composition_ = true;
        const XOS::Common::ScopeExit finish([&]() noexcept { canceling_composition_ = false; });
        ImmNotifyIME(context, NI_COMPOSITIONSTR, CPS_CANCEL, 0);
    }
    if (!editor_enabled_ || editor_focus_session_ != state.focus_session_ || handle_ != window ||
        state.height_ <= 0) {
        return;
    }

    const auto x = static_cast<LONG>(std::lround(state.x_ * metrics_.scale_));
    const auto y = static_cast<LONG>(std::lround(state.y_ * metrics_.scale_));
    const auto bottom =
        static_cast<LONG>(std::lround((state.y_ + state.height_) * metrics_.scale_));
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
    // A missing or empty result must never replace the user's selected text.
    if (result && !result->empty()) {
        TextInputEvent event;
        event.type_ = TextInputEvent::Type::COMMIT;
        event.text_ = std::move(*result);
        DispatchTextInput(event);
    }
    // Committing can run a change listener that focuses another editor.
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
    const auto dpi = GetDpiForWindow(handle_);
    RECT       bounds{0, 0, MulDiv(width, dpi, 96), MulDiv(height, dpi, 96)};
    if (!AdjustWindowRectExForDpi(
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
    if (gpu_) {
        // The drawable may cover the entire host update region.
        RedrawWindow(handle_, nullptr, nullptr, RDW_INVALIDATE | RDW_INTERNALPAINT | RDW_NOCHILDREN);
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
        SetWindowLongPtrW(handle_, GWL_EXSTYLE, (style & ~WS_EX_NOREDIRECTIONBITMAP) | WS_EX_LAYERED);
        // Apply the cached window style before UpdateLayeredWindowIndirect receives a bitmap.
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
 * @brief Acquire the frame backing requested during window creation.
 * @param metrics Current drawable dimensions.
 * @return GPU target or CPU bitmap in the configured mode.
 */
sk_sp<SkSurface> Win32Window::AcquireFrameSurface(WindowMetrics metrics) {
    if (!gpu_ && next_gpu_backend_ != Win32GpuBackend::END) {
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
    // A nested message can change the client before WM_SIZE, even on the first
    // snap, restore or programmatic resize outside the modal sizing loop.
    RECT client{};
    if (!handle_ || !GetClientRect(handle_, &client)) {
        return false;
    }
    const auto dpi = GetDpiForWindow(handle_);
    if (IsIconic(handle_) || surface.width() != client.right || surface.height() != client.bottom ||
        (dpi && metrics_.scale_ != dpi / 96.f)) {
        UpdateMetrics();
        return false;
    }
    if (const auto drawable = gpu_ ? gpu_->GetNativeDrawable() : nullptr) {
        RECT child{};
        if (!GetClientRect(drawable, &child) || child.right != client.right || child.bottom != client.bottom) {
            RetryGeometryFrame();
            return false;
        }
    }
    const auto revision = GetPlacementRevision();
    const bool submitted = gpu_ ? gpu_->Present(surface) : Window::PresentFrameSurface(surface);
    if (submitted && revision == GetPlacementRevision()) {
        resize_pending_ = false;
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
            // Retire the child before the next WM_PAINT acquires a newly clipped native DC.
            gpu_.reset();
            gpu_drawable_exposed_ = false;
            if (!IsClosed()) {
                if (layered_ && next_gpu_backend_ == Win32GpuBackend::END) {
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
        return layered_surface_ && pixels.addr() == layered_surface_->GetPixels() &&
               layered_surface_->Present(handle_);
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
    switch (action) {
    case WindowFrameAction::ACTIVATE:
        ShowWindow(handle_, IsIconic(handle_) ? SW_RESTORE : SW_SHOW);
        return SetForegroundWindow(handle_) != FALSE;
    case WindowFrameAction::HIDE:
        ShowWindow(handle_, SW_HIDE);
        return !IsWindowVisible(handle_);
    case WindowFrameAction::TOGGLE_MAXIMIZE:
        ShowWindow(handle_, IsZoomed(handle_) ? SW_RESTORE : SW_MAXIMIZE);
        return true;
    case WindowFrameAction::MINIMIZE: ShowWindow(handle_, SW_MINIMIZE); return true;
    case WindowFrameAction::MAXIMIZE: ShowWindow(handle_, SW_MAXIMIZE); return true;
    case WindowFrameAction::RESTORE:  ShowWindow(handle_, SW_RESTORE); return true;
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
