/**
 * @file egl-renderer.cc
 * @brief Initializes and scopes a native GLES device for Skia.
 */

#include "egl-renderer.h"

#include "include/core/SkColorSpace.h"
#include "include/gpu/ganesh/GrBackendSurface.h"
#include "include/gpu/ganesh/SkSurfaceGanesh.h"
#include "include/gpu/ganesh/gl/GrGLAssembleInterface.h"
#include "include/gpu/ganesh/gl/GrGLBackendSurface.h"
#include "include/gpu/ganesh/gl/GrGLDirectContext.h"
#include "include/gpu/ganesh/gl/GrGLInterface.h"

#include <EGL/eglext.h>

#include <algorithm>

namespace XOS::UI::Detail {
namespace {

/**
 * @brief GL_RGB8 format of a default framebuffer with no alpha component.
 */
constexpr GrGLenum kRgb8 = 0x8051;

/**
 * @brief GL_RGBA8 format of a default framebuffer with an 8-bit alpha component.
 */
constexpr GrGLenum kRgba8 = 0x8058;

/**
 * @brief Query a configuration attribute, using a negative result for an EGL failure.
 * @param display EGL display that owns the configuration.
 * @param config Candidate window configuration.
 * @param key EGL configuration attribute.
 * @return Attribute value or -1 when EGL cannot report it.
 */
EGLint GetAttribute(EGLDisplay display, EGLConfig config, EGLint key) {
    EGLint value = -1;
    return eglGetConfigAttrib(display, config, key, &value) ? value : -1;
}

/**
 * @brief Enumerate window configurations that Skia can wrap as RGB8 or RGBA8.
 * @param display Initialized EGL display.
 * @param requireAlpha True to require eight-bit alpha.
 * @return Configurations in EGL preference order.
 */
std::vector<EGLConfig> GetWindowConfigs(EGLDisplay display, bool requireAlpha) {
    const EGLint attributes[]{
        EGL_SURFACE_TYPE,
        EGL_WINDOW_BIT,
        EGL_RENDERABLE_TYPE,
        EGL_OPENGL_ES3_BIT,
        EGL_RED_SIZE,
        8,
        EGL_GREEN_SIZE,
        8,
        EGL_BLUE_SIZE,
        8,
        EGL_ALPHA_SIZE,
        requireAlpha ? 8 : 0,
        EGL_SAMPLES,
        0,
        EGL_NONE};
    EGLint count = 0;
    if (display == EGL_NO_DISPLAY || !eglChooseConfig(display, attributes, nullptr, 0, &count) ||
        count <= 0) {
        return {};
    }
    std::vector<EGLConfig> configs(count);
    if (!eglChooseConfig(display, attributes, configs.data(), count, &count)) {
        return {};
    }
    configs.resize(count);
    std::erase_if(configs, [&](EGLConfig config) {
        const auto get   = [&](EGLint key) { return GetAttribute(display, config, key); };
        const auto alpha = get(EGL_ALPHA_SIZE);
        return (alpha != 8 && (requireAlpha || alpha != 0)) || get(EGL_SAMPLES) != 0 ||
               get(EGL_RED_SIZE) != 8 || get(EGL_GREEN_SIZE) != 8 || get(EGL_BLUE_SIZE) != 8 ||
               get(EGL_STENCIL_SIZE) < 0;
    });
    return configs;
}
}

/**
 * @brief Match the window visual and create an EGL window framebuffer.
 * @param display Initialized EGL platform display.
 * @param nativeWindow Native window handle consumed by EGL.
 * @param visual Required native visual, or empty for Wayland.
 * @param requireAlpha True to preserve the framebuffer's per-pixel alpha.
 * @param allowPacedSwap True when the platform can use a one-tick EGL swap interval.
 */
EglRenderer::EglRenderer(
    EGLDisplay            display,
    void*                 nativeWindow,
    std::optional<EGLint> visual,
    bool                  requireAlpha,
    bool                  allowPacedSwap)
    : display_(display) {
    const auto configs = GetWindowConfigs(display_, requireAlpha);
    // Prefer immediate swaps so the window's native frame clock controls pacing.
    for (EGLint swapInterval = 0; swapInterval <= static_cast<EGLint>(allowPacedSwap);
         ++swapInterval) {
        for (const auto config : configs) {
            const auto get = [&](EGLint key) { return GetAttribute(display_, config, key); };
            if ((visual && get(EGL_NATIVE_VISUAL_ID) != *visual) ||
                get(EGL_MIN_SWAP_INTERVAL) != swapInterval) {
                continue;
            }
            const auto alpha   = get(EGL_ALPHA_SIZE);
            const auto stencil = get(EGL_STENCIL_SIZE);
            drawable_ = eglCreatePlatformWindowSurface(display_, config, nativeWindow, nullptr);
            if (drawable_ != EGL_NO_SURFACE) {
                window_format_        = alpha ? kRgba8 : kRgb8;
                window_stencil_bits_  = stencil;
                window_swap_interval_ = swapInterval;
                Initialize(config);
                return;
            }
        }
    }
}

/**
 * @brief Find X11 visual IDs that can use a Skia-compatible RGBA8 window configuration.
 * @param display Initialized EGL display, potentially unavailable.
 * @return Visual IDs suitable for matching against XRender's ARGB32 format.
 */
std::vector<EGLint> EglRenderer::GetAlphaVisuals(EGLDisplay display) {
    std::vector<EGLint> visuals;
    for (const auto config : GetWindowConfigs(display, true)) {
        const auto visual   = GetAttribute(display, config, EGL_NATIVE_VISUAL_ID);
        const auto interval = GetAttribute(display, config, EGL_MIN_SWAP_INTERVAL);
        if (visual > 0 && interval >= 0 && interval <= 1) {
            visuals.push_back(visual);
        }
    }
    return visuals;
}

/**
 * @brief Open a private Skia GLES context on the chosen drawing surface.
 * @param config Configuration used to create that surface.
 */
void EglRenderer::Initialize(EGLConfig config) {
    if (drawable_ == EGL_NO_SURFACE) {
        return;
    }
    const auto previousApi = eglQueryAPI();
    if (!eglBindAPI(EGL_OPENGL_ES_API)) {
        return;
    }
    const EGLint attributes[]{EGL_CONTEXT_CLIENT_VERSION, 3, EGL_NONE};
    egl_context_ = eglCreateContext(display_, config, EGL_NO_CONTEXT, attributes);
    if (Bind()) {
        if (eglSwapInterval(display_, window_swap_interval_)) {
            context_ = GrDirectContexts::MakeGL(GrGLMakeAssembledGLESInterface(
                nullptr, [](void*, const char* name) { return eglGetProcAddress(name); }));
        }
        Finish();
    }
    eglBindAPI(previousApi);
}

/**
 * @brief Retire the graphics context with Skia resources still valid on its native thread.
 */
EglRenderer::~EglRenderer() {
    if (context_) {
        if (Bind()) {
            surface_.reset();
            context_->releaseResourcesAndAbandonContext();
            Finish();
        } else {
            context_->abandonContext();
        }
    }
    if (drawable_ != EGL_NO_SURFACE) {
        eglDestroySurface(display_, drawable_);
    }
    if (egl_context_ != EGL_NO_CONTEXT) {
        eglDestroyContext(display_, egl_context_);
    }
}

/**
 * @brief Report whether GPU rendering is available for the window.
 * @return True for an initialized device.
 */
bool EglRenderer::IsValid() const noexcept {
    return context_ && !failed_;
}

/**
 * @brief Identify the active graphics connection without adopting a nested window's context.
 * @return Window EGL display, or EGL_NO_DISPLAY when this renderer is not bound.
 */
EGLDisplay EglRenderer::GetActiveDisplay() const noexcept {
    return bound_ && eglGetCurrentContext() == egl_context_ ? display_ : EGL_NO_DISPLAY;
}

/**
 * @brief Bind the GLES context and retain the previous binding for a nested native event loop.
 * @return True when this window can render on the current thread.
 */
bool EglRenderer::Bind() noexcept {
    if (bound_) {
        return true;
    }
    if (egl_context_ == EGL_NO_CONTEXT || drawable_ == EGL_NO_SURFACE) {
        return false;
    }
    previous_display_ = eglGetCurrentDisplay();
    previous_draw_    = eglGetCurrentSurface(EGL_DRAW);
    previous_read_    = eglGetCurrentSurface(EGL_READ);
    previous_context_ = eglGetCurrentContext();
    bound_            = eglMakeCurrent(display_, drawable_, drawable_, egl_context_);
    return bound_;
}

/**
 * @brief Wrap the native back buffer at the current drawable size.
 * @param metrics Current physical window dimensions.
 * @param allowPacedSwap True if a one-tick native swap is permitted.
 * @return GPU surface owned by Ganesh, or empty when unavailable.
 */
sk_sp<SkSurface> EglRenderer::Acquire(WindowMetrics metrics, bool allowPacedSwap) {
    // An unpaced paint can use a raster temporarily while retaining a healthy EGL context.
    if (!IsValid() || (!allowPacedSwap && window_swap_interval_ != 0)) {
        return nullptr;
    }
    if (!Bind()) {
        failed_ = true;
        return nullptr;
    }
    if (!surface_ || surface_->width() != metrics.pixel_width_ ||
        surface_->height() != metrics.pixel_height_) {
        const auto target = GrBackendRenderTargets::MakeGL(
            metrics.pixel_width_,
            metrics.pixel_height_,
            1,
            window_stencil_bits_,
            GrGLFramebufferInfo{0, window_format_});
        const auto color = window_format_ == kRgba8 ? kRGBA_8888_SkColorType : kRGB_888x_SkColorType;
        surface_ = SkSurfaces::WrapBackendRenderTarget(
            context_.get(), target, kBottomLeft_GrSurfaceOrigin, color,
            SkColorSpace::MakeSRGB(), nullptr);
        failed_ = !surface_;
    }
    return surface_;
}

/**
 * @brief Flush Skia commands and post the window back buffer to the native server.
 * @param surface Current rendered framebuffer.
 * @return True after EGL accepts the frame.
 */
bool EglRenderer::Swap(SkSurface& surface) {
    context_->flushAndSubmit(&surface);
    failed_ = context_->abandoned() || !eglSwapBuffers(display_, drawable_);
    return !failed_;
}

/**
 * @brief Restore the caller's EGL binding after drawing and submission.
 */
void EglRenderer::Finish() noexcept {
    if (bound_) {
        eglMakeCurrent(
            previous_display_ == EGL_NO_DISPLAY ? display_ : previous_display_,
            previous_draw_,
            previous_read_,
            previous_context_);
        bound_ = false;
    }
}

}
