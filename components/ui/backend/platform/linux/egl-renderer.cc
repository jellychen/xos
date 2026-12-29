/**
 * @file egl-renderer.cc
 * @brief Initializes and scopes a native GLES device for Skia.
 */

#include "egl-renderer.h"

#if defined(XOS_UI_VIDEO_EGL)
#include "video/dma-buf-importer.h"
#endif

#include "include/core/SkColorSpace.h"
#include "include/gpu/ganesh/GrBackendSurface.h"
#include "include/gpu/ganesh/SkSurfaceGanesh.h"
#include "include/gpu/ganesh/gl/GrGLAssembleInterface.h"
#include "include/gpu/ganesh/gl/GrGLBackendSurface.h"
#include "include/gpu/ganesh/gl/GrGLDirectContext.h"
#include "include/gpu/ganesh/gl/GrGLInterface.h"

#include <EGL/eglext.h>

#include <algorithm>
#include <vector>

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
 * @param driver Procedure table that owns the EGL display.
 * @param display EGL display that owns the configuration.
 * @param config Candidate window configuration.
 * @param key EGL configuration attribute.
 * @return Attribute value or -1 when EGL cannot report it.
 */
EGLint GetAttribute(const EglDriver& driver, EGLDisplay display, EGLConfig config, EGLint key) {
    EGLint value = -1;
    return driver.get_config_attrib_(display, config, key, &value) ? value : -1;
}

/**
 * @brief Enumerate window configurations that Skia can wrap as RGB8 or RGBA8.
 * @param display Initialized EGL display.
 * @param requireAlpha True to require eight-bit alpha.
 * @return Configurations in EGL preference order.
 */
std::vector<EGLConfig> GetWindowConfigs(EglDisplay display, bool requireAlpha) {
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
    if (!display.driver_ ||
        !display.driver_->choose_config_(display.handle_, attributes, nullptr, 0, &count) ||
        count <= 0) {
        return {};
    }
    std::vector<EGLConfig> configs(count);
    if (!display.driver_->choose_config_(
            display.handle_, attributes, configs.data(), count, &count)) {
        return {};
    }
    configs.resize(count);
    std::erase_if(configs, [&](EGLConfig config) {
        const auto get = [&](EGLint key) {
            return GetAttribute(*display.driver_, display.handle_, config, key);
        };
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
    EglDisplay            display,
    void*                 nativeWindow,
    std::optional<EGLint> visual,
    bool                  requireAlpha,
    bool                  allowPacedSwap)
    : driver_(*display.driver_), display_(display.handle_) {
    const auto configs = GetWindowConfigs(display, requireAlpha);

    /*
     * Prefer immediate swaps so the window's native frame clock controls pacing.
     */
    for (EGLint swapInterval = 0; swapInterval <= static_cast<EGLint>(allowPacedSwap);
         ++swapInterval) {
        for (const auto config : configs) {
            const auto get = [&](EGLint key) {
                return GetAttribute(driver_, display_, config, key);
            };
            if ((visual && get(EGL_NATIVE_VISUAL_ID) != *visual) ||
                get(EGL_MIN_SWAP_INTERVAL) != swapInterval) {
                continue;
            }
            const auto alpha   = get(EGL_ALPHA_SIZE);
            const auto stencil = get(EGL_STENCIL_SIZE);
            drawable_ = driver_.create_window_surface_(display_, config, nativeWindow, nullptr);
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
 * @brief Open a private Skia GLES context on the chosen drawing surface.
 * @param config Configuration used to create that surface.
 */
void EglRenderer::Initialize(EGLConfig config) {
    if (drawable_ == EGL_NO_SURFACE) {
        return;
    }
    const auto previousApi = driver_.query_api_();
    if (!driver_.bind_api_(EGL_OPENGL_ES_API)) {
        return;
    }
    const EGLint attributes[]{EGL_CONTEXT_CLIENT_VERSION, 3, EGL_NONE};
    egl_context_ = driver_.create_context_(display_, config, EGL_NO_CONTEXT, attributes);
    if (Bind()) {
        if (driver_.swap_interval_(display_, window_swap_interval_)) {
            auto functions = GrGLMakeAssembledGLESInterface(
                const_cast<EglDriver*>(&driver_), [](void* state, const char* name) {
                    return static_cast<const EglDriver*>(state)->get_proc_address_(name);
                });
            context_ = GrDirectContexts::MakeGL(functions);
#if defined(XOS_UI_VIDEO_EGL)
            if (context_ && functions) {
                video_ = std::make_unique<DmaBufImporter>(*context_, functions, driver_, display_);
            }
#endif
        }
#if defined(XOS_UI_HAS_NERION)
        if (context_) {
            nerion_ = std::make_unique<NerionHost>(
                *context_,
                Nerion::IsolatedOptions{
                    .angle_library_directory_ = driver_.LibraryDirectory(),
                    .gles_binding_            = Nerion::GlesBinding::DYNAMIC,
                    .host_                    = Nerion::HostGraphics::CurrentGles()});
        }
#endif
        Finish();
    }
    driver_.bind_api_(previousApi);
}

/**
 * @brief Retire the graphics context with Skia resources still valid on its native thread.
 */
EglRenderer::~EglRenderer() {
    if (context_) {
        if (Bind()) {
#if defined(XOS_UI_HAS_NERION)
            nerion_.reset();
#endif
            surface_.reset();
            context_->releaseResourcesAndAbandonContext();
#if defined(XOS_UI_VIDEO_EGL)
            if (video_) {
                video_->Drain();
                video_.reset();
            }
#endif
            Finish();
        } else {
            context_->abandonContext();
#if defined(XOS_UI_HAS_NERION)
            nerion_.reset();
#endif
        }
    }
    if (drawable_ != EGL_NO_SURFACE) {
        driver_.destroy_surface_(display_, drawable_);
    }
    if (egl_context_ != EGL_NO_CONTEXT) {
        driver_.destroy_context_(display_, egl_context_);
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
    return &driver_ == &EglDriver::System() && bound_ && driver_.current_context_() == egl_context_
               ? display_
               : EGL_NO_DISPLAY;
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
    previous_display_ = driver_.current_display_();
    previous_draw_    = driver_.current_surface_(EGL_DRAW);
    previous_read_    = driver_.current_surface_(EGL_READ);
    previous_context_ = driver_.current_context_();
    bound_            = driver_.make_current_(display_, drawable_, drawable_, egl_context_);
    return bound_;
}

/**
 * @brief Check whether the current surface matches the requested frame size.
 * @param width Horizontal extent in the target coordinate space.
 * @param height Vertical extent in the target coordinate space.
 * @return True if the operation succeeds.
 */
bool EglRenderer::MatchesDrawable(int width, int height) noexcept {
    EGLint actualWidth = 0, actualHeight = 0;
    if (!driver_.query_surface_(display_, drawable_, EGL_WIDTH, &actualWidth) ||
        !driver_.query_surface_(display_, drawable_, EGL_HEIGHT, &actualHeight)) {
        failed_ = true;
        return false;
    }
    return actualWidth == width && actualHeight == height;
}

/**
 * @brief Wrap the native back buffer at the current drawable size.
 * @param metrics Current physical window dimensions.
 * @param allowPacedSwap True if a one-tick native swap is permitted.
 * @return GPU surface owned by Ganesh, or empty when unavailable.
 */
sk_sp<SkSurface> EglRenderer::Acquire(WindowMetrics metrics, bool allowPacedSwap) {
    /*
     * An unpaced paint can use a raster temporarily while retaining a healthy EGL context.
     */
    if (!IsValid() || (!allowPacedSwap && window_swap_interval_ != 0)) {
        return nullptr;
    }
    if (!Bind()) {
        failed_ = true;
        return nullptr;
    }

    /*
     * Wrapping the default FBO with the requested extent does not resize it.
     */
    if (!MatchesDrawable(metrics.pixel_width_, metrics.pixel_height_)) {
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
        const auto color =
            window_format_ == kRgba8 ? kRGBA_8888_SkColorType : kRGB_888x_SkColorType;
        surface_ = SkSurfaces::WrapBackendRenderTarget(
            context_.get(),
            target,
            kBottomLeft_GrSurfaceOrigin,
            color,
            SkColorSpace::MakeSRGB(),
            nullptr);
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
#if defined(XOS_UI_VIDEO_EGL)
    if (video_ && !context_->abandoned()) {
        video_->Collect();
    }
#endif
    if (!MatchesDrawable(surface.width(), surface.height())) {
        return false;
    }
    failed_ = context_->abandoned() || !driver_.swap_buffers_(display_, drawable_);
    return !failed_;
}

/**
 * @brief Restore the caller's EGL binding after drawing and submission.
 */
void EglRenderer::Finish() noexcept {
    if (bound_) {
        driver_.make_current_(
            previous_display_ == EGL_NO_DISPLAY ? display_ : previous_display_,
            previous_draw_,
            previous_read_,
            previous_context_);
        bound_ = false;
    }
}

}
