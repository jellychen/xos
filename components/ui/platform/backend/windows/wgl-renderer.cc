/**
 * @file wgl-renderer.cc
 * @brief Implements Ganesh GPU rasterization using the installed Windows graphics driver.
 */

#include "wgl-renderer.h"

#include "include/core/SkColorSpace.h"
#include "include/gpu/ganesh/GrBackendSurface.h"
#include "include/gpu/ganesh/SkSurfaceGanesh.h"
#include "include/gpu/ganesh/gl/GrGLBackendSurface.h"
#include "include/gpu/ganesh/gl/GrGLDirectContext.h"

#include <cstdint>

namespace XOS::UI::Detail {
namespace {

/**
 * @brief Window class for a private, input-transparent GPU drawing surface.
 */
constexpr wchar_t kDrawableClass[] = L"NXR.WglDrawable";

/**
 * @brief Delegate child exposure to the host paint procedure and let input reach the host.
 * @param window Child drawable receiving the native message.
 * @param message Windows message identifier.
 * @param wParam Message-specific word.
 * @param lParam Message-specific data.
 * @return Win32 message result.
 */
LRESULT CALLBACK DispatchDrawable(HWND window, UINT message, WPARAM wParam, LPARAM lParam) {
    switch (message) {
    case WM_NCHITTEST:     return HTTRANSPARENT;
    case WM_ERASEBKGND:    return 1;
    case WM_PAINT: {
        PAINTSTRUCT paint{};
        BeginPaint(window, &paint);
        EndPaint(window, &paint);
        if (const auto parent = GetParent(window)) {
            RedrawWindow(parent, nullptr, nullptr, RDW_INTERNALPAINT | RDW_NOCHILDREN);
        }
        return 0;
    }
    }
    return DefWindowProcW(window, message, wParam, lParam);
}

/**
 * @brief Allocate a hidden child so choosing a GL pixel format never modifies the host.
 * @param parent Host that owns layout, input and fallback painting.
 * @return Owned drawing HWND, or null on native creation failure.
 */
HWND CreateDrawable(HWND parent) {
    const auto instance = GetModuleHandleW(nullptr);
    WNDCLASSW windowClass{};
    windowClass.style         = CS_OWNDC;
    windowClass.lpfnWndProc   = DispatchDrawable;
    windowClass.hInstance     = instance;
    windowClass.lpszClassName = kDrawableClass;
    if (!RegisterClassW(&windowClass) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS) {
        return nullptr;
    }
    return CreateWindowExW(WS_EX_NOPARENTNOTIFY, kDrawableClass, nullptr,
                           WS_CHILD | WS_CLIPSIBLINGS, 0, 0, 1, 1,
                           parent, nullptr, instance, nullptr);
}

}

/**
 * @brief Give the host its own native GPU child, independent of GDI fallback.
 * @param parent Borrowed non-layered application window.
 */
WglRenderer::WglRenderer(HWND parent)
    : drawable_(CreateDrawable(parent)), device_(drawable_ ? GetDC(drawable_) : nullptr) {
    if (!device_) {
        return;
    }
    PIXELFORMATDESCRIPTOR request{};
    request.nSize = sizeof(request);
    request.nVersion = 1;
    request.dwFlags = PFD_DRAW_TO_WINDOW | PFD_SUPPORT_OPENGL | PFD_DOUBLEBUFFER;
    request.iPixelType = PFD_TYPE_RGBA;
    request.cColorBits = 32;
    request.cAlphaBits = 8;
    request.iLayerType = PFD_MAIN_PLANE;
    const auto format = ChoosePixelFormat(device_, &request);
    PIXELFORMATDESCRIPTOR selected{};
    if (!format || !DescribePixelFormat(device_, format, sizeof(selected), &selected) ||
        ((selected.dwFlags & PFD_GENERIC_FORMAT) && !(selected.dwFlags & PFD_GENERIC_ACCELERATED)) ||
        !(selected.dwFlags & PFD_DOUBLEBUFFER) || selected.cRedBits != 8 ||
        selected.cGreenBits != 8 || selected.cBlueBits != 8 ||
        (selected.cAlphaBits != 0 && selected.cAlphaBits != 8) ||
        !SetPixelFormat(device_, format, &selected)) {
        return;
    }
    has_alpha_ = selected.cAlphaBits == 8;
    stencil_bits_ = selected.cStencilBits;
    wgl_context_ = wglCreateContext(device_);
    if (Bind()) {
        // DXGI supplies the window's display clock. Avoid a second wait inside the swap.
        const auto address = wglGetProcAddress("wglSwapIntervalEXT");
        const auto value = reinterpret_cast<std::uintptr_t>(address);
        if (value > 3 && value != static_cast<std::uintptr_t>(-1)) {
            reinterpret_cast<BOOL(WINAPI*)(int)>(address)(0);
        }
        context_ = GrDirectContexts::MakeGL();
        Finish();
    }
}

/**
 * @brief Retire GPU resources while the owning WGL context can still be bound.
 */
WglRenderer::~WglRenderer() {
    if (context_) {
        if (Bind()) {
            surface_.reset();
            context_->releaseResourcesAndAbandonContext();
            Finish();
        } else {
            context_->abandonContext();
        }
    }
    if (wgl_context_) {
        wglDeleteContext(wgl_context_);
    }
    if (device_) {
        ReleaseDC(drawable_, device_);
    }
    if (drawable_) {
        DestroyWindow(drawable_);
    }
}

/**
 * @brief Report whether the installed driver can rasterize the window on the GPU.
 * @return True for a usable Ganesh device.
 */
bool WglRenderer::IsValid() const noexcept {
    return context_ && !swap_failed_;
}

/**
 * @brief Bind the window's context without changing the previous binding permanently.
 * @return True if the native context is current.
 */
bool WglRenderer::Bind() noexcept {
    if (bound_) {
        return true;
    }
    if (!wgl_context_) {
        return false;
    }
    previous_device_ = wglGetCurrentDC();
    previous_context_ = wglGetCurrentContext();
    bound_ = wglMakeCurrent(device_, wgl_context_) != FALSE;
    return bound_;
}

/**
 * @brief Wrap the HWND's back buffer at the current client size.
 * @param metrics Current physical window dimensions.
 * @return Render target ready for GPU drawing, or empty on failure.
 */
sk_sp<SkSurface> WglRenderer::Acquire(WindowMetrics metrics) {
    if (!IsValid() || !IsWindow(drawable_) || !Bind()) {
        return nullptr;
    }
    if (!surface_ || surface_->width() != metrics.pixel_width_ ||
        surface_->height() != metrics.pixel_height_) {
        // Stay below native children such as WebView. The host will paint new geometry once.
        if (!SetWindowPos(drawable_, HWND_BOTTOM, 0, 0, metrics.pixel_width_,
                          metrics.pixel_height_, SWP_NOACTIVATE | SWP_SHOWWINDOW)) {
            return nullptr;
        }
        constexpr GrGLenum kRgb8 = 0x8051;
        constexpr GrGLenum kRgba8 = 0x8058;
        const auto target = GrBackendRenderTargets::MakeGL(
            metrics.pixel_width_, metrics.pixel_height_, 1, stencil_bits_,
            GrGLFramebufferInfo{0, has_alpha_ ? kRgba8 : kRgb8});
        surface_ = SkSurfaces::WrapBackendRenderTarget(
            context_.get(), target, kBottomLeft_GrSurfaceOrigin,
            has_alpha_ ? kRGBA_8888_SkColorType : kRGB_888x_SkColorType,
            SkColorSpace::MakeSRGB(), nullptr);
    }
    return surface_;
}

/**
 * @brief Flush Skia commands and present the HWND's back buffer.
 * @param surface Current Skia frame wrapping the WGL framebuffer.
 * @return True after the native swap accepted the frame.
 */
bool WglRenderer::Swap(SkSurface& surface) {
    context_->flushAndSubmit(&surface);
    swap_failed_ = context_->abandoned() || SwapBuffers(device_) == FALSE;
    if (!swap_failed_) {
        ValidateRect(drawable_, nullptr);
    }
    return !swap_failed_;
}

/**
 * @brief Restore the caller's WGL context after drawing and staging are complete.
 */
void WglRenderer::Finish() noexcept {
    if (bound_) {
        wglMakeCurrent(previous_device_, previous_context_);
        bound_ = false;
    }
}

}
