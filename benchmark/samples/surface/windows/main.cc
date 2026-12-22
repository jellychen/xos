/**
 * @file windows/main.cc
 * @brief Run the Surface lifecycle against actual HWNDs under the Win32 message pump.
 */

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <dwmapi.h>
#include <avrt.h>

#include "../desktop-lifecycle.h"

// Keep testing the usual native host order and confirm that NXR leaves the GDI macros intact.
static_assert(OPAQUE == 2 && HALFTONE == 4);

namespace {

/**
 * @brief Own one Win32 client window for ANGLE or Vulkan presentation.
 */
class Window final {
public:

    /**
     * @brief Create a visible, per-monitor DPI-aware native client.
     * @param width Initial logical client width.
     * @param height Initial logical client height.
     */
    Window(int width, int height) {
        constexpr wchar_t className[] = L"NXRSurfaceSmoke";
        const auto        instance    = GetModuleHandleW(nullptr);
        WNDCLASSEXW       cls{};
        cls.cbSize        = sizeof(cls);
        cls.lpfnWndProc   = WindowProc;
        cls.hCursor       = LoadCursorW(nullptr, MAKEINTRESOURCEW(32512)); // IDC_ARROW
        if (!cls.hCursor) {
            throw std::runtime_error("Could not load the system arrow cursor");
        }
        cls.hInstance     = instance;
        cls.lpszClassName = className;
        if (!RegisterClassExW(&cls) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS) {
            throw std::runtime_error("RegisterClassExW failed");
        }
        // Both window generations start on the same monitor so retained DPI is comparable.
        handle_ = CreateWindowExW(
            WS_EX_NOREDIRECTIONBITMAP,
            className,
            L"Nerion Surface Smoke",
            WS_POPUP,
            112,
            128,
            width,
            height,
            nullptr,
            nullptr,
            instance,
            this);
        if (!handle_) {
            throw std::runtime_error("CreateWindowExW failed");
        }
        try {
            SetSize(width, height);
            ShowWindow(handle_, SW_SHOWNORMAL);
            Pump();
        } catch (...) {
            DestroyWindow(handle_);
            throw;
        }
    }

    /**
     * @brief Destroy the HWND after detaching the renderer.
     */
    ~Window() {
        if (playback_) {
            AvRevertMmThreadCharacteristics(playback_);
        }
        DestroyWindow(handle_);
    }

    /**
     * @brief Dispatch pending native events before attempting to acquire an image.
     */
    void Pump() const {
        MSG message{};
        while (PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE)) {
            TranslateMessage(&message);
            DispatchMessageW(&message);
        }
        if (!IsWindow(handle_)) {
            throw std::runtime_error("Surface smoke window was closed");
        }
    }

    /**
     * @brief Measure physical client bounds and convert Windows DPI to a logical scale.
     * @return Current HWND extent and independent pixel density.
     */
    [[nodiscard]] std::pair<XOS::Nerion::PixelSize, float> Layout() const {
        RECT client{};
        if (!GetClientRect(handle_, &client)) {
            throw std::runtime_error("GetClientRect failed");
        }
        return {
            {static_cast<int>(client.right - client.left),
             static_cast<int>(client.bottom - client.top)},
            GetDpiForWindow(handle_) / 96.0f
        };
    }

    /**
     * @brief Resize the native client at its current monitor DPI.
     * @param width New width in logical units.
     * @param height New height in logical units.
     */
    void SetSize(int width, int height) const {
        const auto dpi = GetDpiForWindow(handle_);
        RECT       bounds{0, 0, MulDiv(width, dpi, 96), MulDiv(height, dpi, 96)};
        if (!SetWindowPos(
                handle_,
                nullptr,
                0,
                0,
                bounds.right - bounds.left,
                bounds.bottom - bounds.top,
                SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE)) {
            throw std::runtime_error("Updating the Win32 client extent failed");
        }
    }

    /**
     * @brief Wrap the HWND with the host-managed lifetime used by the renderer.
     * @return Platform Surface referring to this window.
     */
    [[nodiscard]] XOS::Nerion::Surface PresentationSurface() const {
        return XOS::Nerion::Surface::BorrowWin32(handle_).WithCompositorAlpha();
    }

    /**
     * @brief Check the HWND did not change extent unexpectedly during native presentation.
     * @param size Physical extent used for the submitted frame.
     * @param scale Logical-to-physical scale used for that frame.
     */
    void VerifyLayout(XOS::Nerion::PixelSize size, float scale) const {
        RECT window{};
        POINT origin{};
        if (!GetWindowRect(handle_, &window) || !ClientToScreen(handle_, &origin) ||
            window.left != origin.x || window.top != origin.y ||
            window.right - window.left != size.width_ || window.bottom - window.top != size.height_ ||
            (GetWindowLongPtrW(handle_, GWL_STYLE) & (WS_CAPTION | WS_THICKFRAME | WS_SYSMENU)) ||
            !(GetWindowLongPtrW(handle_, GWL_EXSTYLE) & WS_EX_NOREDIRECTIONBITMAP)) {
            throw std::runtime_error("Nerion requires a borderless composition client");
        }
        if (reinterpret_cast<HCURSOR>(GetClassLongPtrW(handle_, GCLP_HCURSOR)) !=
            LoadCursorW(nullptr, MAKEINTRESOURCEW(32512))) {
            throw std::runtime_error("Nerion client has no default arrow cursor");
        }
        if (Layout() != std::pair{size, scale}) {
            throw std::runtime_error("The Win32 client changed during presentation");
        }
    }

    // Register only the interactive animation thread with the multimedia
    // scheduler. Playback continues with normal scheduling if unavailable.
    void BeginPlayback() {
        DWORD index{};
        playback_ = AvSetMmThreadCharacteristicsW(L"Playback", &index);
    }

    [[nodiscard]] bool WaitForDisplay() const {
        return SUCCEEDED(DwmFlush());
    }

    [[nodiscard]] bool ShouldClose() const {
        return closed_;
    }

private:
    static LRESULT CALLBACK WindowProc(HWND window, UINT message, WPARAM w, LPARAM l) {
        if (message == WM_NCCREATE) {
            const auto* create = reinterpret_cast<const CREATESTRUCTW*>(l);
            SetWindowLongPtrW(window, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(create->lpCreateParams));
        }
        auto* self = reinterpret_cast<Window*>(GetWindowLongPtrW(window, GWLP_USERDATA));
        if (!self) {
            return DefWindowProcW(window, message, w, l);
        }
        if (message == WM_CLOSE || (message == WM_KEYDOWN && w == VK_ESCAPE)) {
            self->closed_ = true;
            return 0;
        }
        switch (message) {
        case WM_SETCURSOR:
            if (LOWORD(l) == HTCLIENT) {
                SetCursor(reinterpret_cast<HCURSOR>(GetClassLongPtrW(window, GCLP_HCURSOR)));
                return TRUE;
            }
            break;
        case WM_LBUTTONDOWN: {
            // Client-area dragging avoids a modal nonclient move loop stopping animation.
            RECT rect{};
            POINT point{};
            if (GetWindowRect(window, &rect) && GetCursorPos(&point)) {
                self->drag_ = {point.x - rect.left, point.y - rect.top};
                SetCapture(window);
            }
            return 0;
        }
        case WM_MOUSEMOVE:
            if (GetCapture() == window) {
                POINT point{};
                if (GetCursorPos(&point)) {
                    SetWindowPos(window, nullptr, point.x - self->drag_.x, point.y - self->drag_.y,
                                 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
                }
            }
            return 0;
        case WM_LBUTTONUP:
            if (GetCapture() == window) ReleaseCapture();
            return 0;
        case WM_NCCALCSIZE:
        case WM_NCPAINT:
            return 0;
        case WM_ERASEBKGND:
        case WM_NCACTIVATE:
            return TRUE;
        case WM_NCHITTEST:
            return HTCLIENT;
        }
        return DefWindowProcW(window, message, w, l);
    }


    /**
     * @brief Borrowed by NXR while this host window generation is attached.
     */
    HWND handle_{};
    HANDLE playback_{};
    POINT drag_{};
    bool closed_{};
};

}  // namespace

/**
 * @brief Start the Win32 Surface regression on the thread that owns the windows.
 * @param argc Number of native program arguments.
 * @param argv Optional GLES, Vulkan or D3D12 selection, ANGLE directory and capture options.
 * @return One on failure or zero after rendering into both window generations.
 */
int main(int argc, char** argv) {
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    try {
        return XOS::Nerion::Benchmark::RunDesktopLifecycle<Window>(argc, argv, XOS::Nerion::Backend::GLES);
    } catch (const std::exception& error) {
        std::cerr << "NXR_SURFACE_SMOKE_FAILED " << error.what() << '\n';
        return 1;
    }
}
