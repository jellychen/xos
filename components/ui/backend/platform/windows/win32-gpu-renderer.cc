/**
 * @file win32-gpu-renderer.cc
 * @brief Selects native GPU transports while preserving the host HWND on fallback.
 */

#include "win32-gpu-renderer.h"

#include "angle-renderer.h"
#include "d3d-renderer.h"
#include "vulkan-renderer.h"

namespace XOS::UI::Detail {
namespace {

/**
 * @brief Native class of input-transparent children used as GPU drawables.
 */
constexpr wchar_t kDrawableClass[] = L"NXR.GpuDrawable";

/**
 * @brief Route child exposure to the same Win32 paint that lays out the scene.
 * @param window GPU drawable receiving the native message.
 * @param message Native message identifier.
 * @param wParam First message argument.
 * @param lParam Second message argument.
 * @return Win32 message result.
 */
LRESULT CALLBACK DispatchDrawable(HWND window, UINT message, WPARAM wParam, LPARAM lParam) {
    switch (message) {
    case WM_NCHITTEST:  return HTTRANSPARENT;
    case WM_ERASEBKGND: return 1;
    case WM_PAINT:      {
        if (!GetUpdateRect(window, nullptr, FALSE)) {
            return 0;
        }
        PAINTSTRUCT paint{};
        BeginPaint(window, &paint);
        EndPaint(window, &paint);
        if (const auto parent = GetParent(window)) {
            SendMessageW(parent, kWin32GpuDrawableExposed, reinterpret_cast<WPARAM>(window), 0);
        }
        return 0;
    }
    }
    return DefWindowProcW(window, message, wParam, lParam);
}

}

/**
 * @brief Keep native swap chains isolated from the GDI host and browser children.
 * @param parent Borrowed host HWND.
 * @param composited True for a child with a per-pixel alpha surface.
 * @return Owned drawable window or null on failure.
 */
HWND CreateGpuDrawable(HWND parent, bool composited) {
    const auto instance = GetModuleHandleW(nullptr);
    WNDCLASSW  windowClass{};
    windowClass.style         = CS_OWNDC;
    windowClass.lpfnWndProc   = DispatchDrawable;
    windowClass.hInstance     = instance;
    windowClass.lpszClassName = kDrawableClass;
    RECT bounds{};
    if ((!RegisterClassW(&windowClass) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS) ||
        !GetClientRect(parent, &bounds)) {
        return nullptr;
    }
    return CreateWindowExW(
        WS_EX_NOPARENTNOTIFY | (composited ? WS_EX_NOREDIRECTIONBITMAP : 0),
        kDrawableClass,
        nullptr,
        WS_CHILD | WS_CLIPSIBLINGS,
        0,
        0,
        bounds.right,
        bounds.bottom,
        parent,
        nullptr,
        instance,
        nullptr);
}

/**
 * @brief Apply physical dimensions without activating or raising the drawable above controls.
 * @param drawable Borrowed live child HWND.
 * @param metrics Current physical client size.
 * @return True if the requested geometry has been applied.
 */
bool SizeGpuDrawable(HWND drawable, WindowMetrics metrics) {
    return SetWindowPos(
               drawable,
               HWND_BOTTOM,
               0,
               0,
               metrics.pixel_width_,
               metrics.pixel_height_,
               SWP_NOACTIVATE | SWP_SHOWWINDOW) != FALSE;
}

/**
 * @brief Probe each hardware API until one can directly present in the requested window.
 * @param window Borrowed live Win32 host.
 * @param layered Whether the drawable needs compositor alpha.
 * @param next Fallback cursor retained per window.
 * @param allowFallback Whether to advance beyond the selected API.
 * @return The first working renderer, or empty when there are no more candidates.
 */
std::unique_ptr<Win32GpuRenderer>
CreateWin32GpuRenderer(HWND window, bool layered, Win32GpuBackend& next, bool allowFallback) {
    while (next != Win32GpuBackend::NONE) {
        const auto candidate = next;
        next = allowFallback ? static_cast<Win32GpuBackend>(static_cast<int>(next) + 1)
                             : Win32GpuBackend::NONE;
        std::unique_ptr<Win32GpuRenderer> renderer;
        switch (candidate) {
        case Win32GpuBackend::ANGLE_VULKAN:
        case Win32GpuBackend::ANGLE_D3D:
#if !defined(NXR_UI_D3D12_ONLY)
            renderer = CreateAngleRenderer(window, layered, candidate);
#endif
            break;
        case Win32GpuBackend::VULKAN:
#if defined(NXR_UI_VULKAN)
            renderer = CreateVulkanRenderer(window, layered);
#endif
            break;
        case Win32GpuBackend::D3D:
#if defined(NXR_UI_WINDOWS_D3D)
            renderer = std::make_unique<D3dRenderer>(window, layered);
#endif
            break;
        case Win32GpuBackend::NONE: break;
        }
        if (renderer && renderer->IsValid()) {
            return renderer;
        }
    }
    return nullptr;
}

}
