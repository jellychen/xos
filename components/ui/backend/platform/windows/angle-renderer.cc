/**
 * @file angle-renderer.cc
 * @brief Renders Ganesh frames into hardware ANGLE-backed Win32 buffers.
 */

#include "../../../renderer/nerion-host.h"

#include "angle-renderer.h"

#include "win32-angle-api.h"

#include "common/functional/scope-exit.h"

#if defined(XOS_UI_VIDEO_EGL)
#include "video/angle-video-importer.h"
#endif

#include "include/core/SkColorSpace.h"
#include "include/gpu/ganesh/GrBackendSurface.h"
#include "include/gpu/ganesh/GrDirectContext.h"
#include "include/gpu/ganesh/SkSurfaceGanesh.h"
#include "include/gpu/ganesh/gl/GrGLAssembleInterface.h"
#include "include/gpu/ganesh/gl/GrGLBackendSurface.h"
#include "include/gpu/ganesh/gl/GrGLDirectContext.h"

#include <string_view>

namespace XOS::UI::Detail {
namespace {

/**
 * @brief EGL constants used by the Win32 ANGLE ABI.
 */
enum Egl : int {
    /**
     * @brief Red size egl for the angle renderer.
     */
    RED_SIZE = 0x3024,

    /**
     * @brief Green size egl for the angle renderer.
     */
    GREEN_SIZE = 0x3023,

    /**
     * @brief Blue size egl for the angle renderer.
     */
    BLUE_SIZE = 0x3022,

    /**
     * @brief Alpha size egl for the angle renderer.
     */
    ALPHA_SIZE = 0x3021,

    /**
     * @brief Stencil size egl for the angle renderer.
     */
    STENCIL_SIZE = 0x3026,

    /**
     * @brief Surface type egl for the angle renderer.
     */
    SURFACE_TYPE = 0x3033,

    /**
     * @brief Renderable type egl for the angle renderer.
     */
    RENDERABLE_TYPE = 0x3040,

    /**
     * @brief Window bit egl for the angle renderer.
     */
    WINDOW_BIT = 0x0004,

    /**
     * @brief Opengl es2 bit egl for the angle renderer.
     */
    OPENGL_ES2_BIT = 0x0004,

    /**
     * @brief Sample buffers egl for the angle renderer.
     */
    SAMPLE_BUFFERS = 0x3032,

    /**
     * @brief Min swap interval egl for the angle renderer.
     */
    MIN_SWAP_INTERVAL = 0x303B,

    /**
     * @brief None egl for the angle renderer.
     */
    NONE = 0x3038,

    /**
     * @brief Context client version egl for the angle renderer.
     */
    CONTEXT_CLIENT_VERSION = 0x3098,

    /**
     * @brief Opengl es api egl for the angle renderer.
     */
    OPENGL_ES_API = 0x30A0,

    /**
     * @brief Present an ANGLE surface through DirectComposition.
     */
    DIRECT_COMPOSITION_ANGLE = 0x33A5,

    /**
     * @brief Width egl for the angle renderer.
     */
    WIDTH = 0x3057,

    /**
     * @brief Height egl for the angle renderer.
     */
    HEIGHT = 0x3056,

    /**
     * @brief Draw egl for the angle renderer.
     */
    DRAW = 0x3059,

    /**
     * @brief Read egl for the angle renderer.
     */
    READ = 0x305A
};

/**
 * @brief Owns one EGL context and a direct hardware drawable for a Win32 window.
 */
class AngleRenderer final : public Win32GpuRenderer {
public:

    /**
     * @brief Set up EGL and validate a hardware Ganesh window surface.
     * @param window Live host window.
     * @param layered True for premultiplied DirectComposition.
     * @param vulkan True for ANGLE Vulkan, false for ANGLE D3D11.
     */
    AngleRenderer(HWND window, bool layered, bool vulkan)
        : api_(Win32AngleApi::Get()), layered_(layered) {
        display_ = api_.GetDisplay(vulkan);
        if (!display_ ||
            (layered_ && !api_.HasDisplayExtension(display_, "EGL_ANGLE_direct_composition"))) {
            return;
        }
        const int configAttributes[]{
            SURFACE_TYPE,
            WINDOW_BIT,
            RENDERABLE_TYPE,
#if defined(XOS_UI_HAS_NERION) && defined(NXR_HAS_GLES)
            /*
             * EGL_OPENGL_ES3_BIT_KHR for the shared Nerion/Ganesh device.
             */
            0x0040,
#else
            OPENGL_ES2_BIT,
#endif
            RED_SIZE,
            8,
            GREEN_SIZE,
            8,
            BLUE_SIZE,
            8,
            ALPHA_SIZE,
            8,
            STENCIL_SIZE,
            8,
            SAMPLE_BUFFERS,
            0,
            NONE};
        int count       = 0;
        int minInterval = 0;
        if (!api_.choose_config_(display_, configAttributes, &config_, 1, &count) || !count ||
            !api_.get_config_attrib_(display_, config_, MIN_SWAP_INTERVAL, &minInterval) ||
            minInterval != 0 ||
            !api_.get_config_attrib_(display_, config_, STENCIL_SIZE, &stencil_)) {
            return;
        }
        drawable_ = CreateGpuDrawable(window, layered_);
        if (!drawable_ || !CreateSurface()) {
            return;
        }
        const auto previousApi = api_.query_api_();
        if (!api_.bind_api_(OPENGL_ES_API)) {
            return;
        }
        const XOS::Common::ScopeExit restoreApi([&]() noexcept { api_.bind_api_(previousApi); });
#if defined(XOS_UI_HAS_NERION) && defined(NXR_HAS_GLES)
        constexpr int clientVersion = 3;
#else
        constexpr int clientVersion = 2;
#endif
        const int contextAttributes[]{CONTEXT_CLIENT_VERSION, clientVersion, NONE};
#if defined(XOS_UI_VIDEO_EGL)
        /*
         * Prefer GLES3 fences, keeping the existing ES2 window path on older ANGLE drivers.
         */
        if (clientVersion == 2) {
            const int videoContext[]{CONTEXT_CLIENT_VERSION, 3, NONE};
            native_context_ = api_.create_context_(display_, config_, nullptr, videoContext);
        }
#endif
        if (!native_context_) {
            native_context_ = api_.create_context_(display_, config_, nullptr, contextAttributes);
        }
        if (!native_context_ || !Bind()) {
            return;
        }
        const XOS::Common::ScopeExit restoreBinding([&]() noexcept { Finish(); });
        if (!api_.swap_interval_(display_, 0)) {
            return;
        }
        const auto get = [](void* state, const char* name) {
            return reinterpret_cast<GrGLFuncPtr>(
                static_cast<Win32AngleApi*>(state)->GetGlProc(name));
        };
        auto functions = GrGLMakeAssembledGLESInterface(&api_, get);
        if (functions) {
            constexpr GrGLenum kRenderer = 0x1F01;
            const auto*        label =
                reinterpret_cast<const char*>(functions->fFunctions.fGetString(kRenderer));
            const std::string_view renderer = label ? label : "";
            if (renderer.find("SwiftShader") == std::string_view::npos &&
                renderer.find("Microsoft Basic Render Driver") == std::string_view::npos) {
                context_ = GrDirectContexts::MakeGL(functions);
#if defined(XOS_UI_VIDEO_EGL)
                if (context_) {
                    video_ = std::make_unique<AngleVideoImporter>(
                        *context_, functions, api_, display_, vulkan);
                }
#endif
            }
        }
#if defined(XOS_UI_HAS_NERION)
        if (context_) {
            nerion_ = std::make_unique<NerionHost>(
                *context_,
                Nerion::IsolatedOptions{
                    .gles_binding_ = Nerion::GlesBinding::DYNAMIC,
                    .host_         = Nerion::HostGraphics::CurrentGles()});
        }
#endif
        valid_ = static_cast<bool>(context_);
    }

    /**
     * @brief Retire Skia and EGL resources before destroying the native child.
     */
    ~AngleRenderer() override {
        if (context_) {
            if (Bind()) {
#if defined(XOS_UI_HAS_NERION)
                nerion_.reset();
#endif
                frame_.reset();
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
                frame_.reset();
            }
        }
        if (native_context_) {
            api_.destroy_context_(display_, native_context_);
        }
        if (surface_) {
            api_.destroy_surface_(display_, surface_);
        }
        if (drawable_ && IsWindow(drawable_)) {
            DestroyWindow(drawable_);
        }
    }

    /**
     * @brief Report whether the native EGL transport is operational.
     * @return True until a native create, acquire or swap permanently fails.
     */
    [[nodiscard]] bool IsValid() const noexcept override {
        return valid_;
    }

    /**
     * @brief Get the child window that owns the EGL surface.
     * @return Borrowed HWND for the lifetime of this renderer.
     */
    [[nodiscard]] HWND GetNativeDrawable() const noexcept override {
        return drawable_;
    }

    /**
     * @brief Bind and wrap the current EGL back buffer as a Ganesh target.
     * @param metrics Physical size for the current Win32 paint.
     * @return Skia frame, or empty after an unrecoverable failure.
     */
    [[nodiscard]] sk_sp<SkSurface> Acquire(WindowMetrics metrics) override {
        if (!IsWindow(drawable_) || !Bind()) {
            valid_ = false;
            return {};
        }
        if (frame_ && frame_->width() == metrics.pixel_width_ &&
            frame_->height() == metrics.pixel_height_) {
            return frame_;
        }
        int        width     = 0;
        int        height    = 0;
        const auto querySize = [&] {
            return api_.query_surface_(display_, surface_, WIDTH, &width) &&
                   api_.query_surface_(display_, surface_, HEIGHT, &height);
        };
        if (!SizeGpuDrawable(drawable_, metrics) || !querySize()) {
            valid_ = false;
            return {};
        }
        frame_.reset();
        if (width != metrics.pixel_width_ || height != metrics.pixel_height_) {
            /*
             * Update providers whose back-buffer extent still reflects the previous HWND size.
             */
            context_->flushAndSubmit();
            Finish();
            api_.destroy_surface_(display_, surface_);
            surface_ = nullptr;
            if (!CreateSurface() || !Bind() || !api_.swap_interval_(display_, 0) || !querySize()) {
                valid_ = false;
                return {};
            }

            /*
             * A nested WM_SIZE can overtake EGL surface creation. Never describe an
             * older framebuffer to Skia using the requested dimensions.
             */
            if (width != metrics.pixel_width_ || height != metrics.pixel_height_) {
                return {};
            }
        }
        constexpr GrGLenum kRgba8 = 0x8058;
        const auto         target = GrBackendRenderTargets::MakeGL(
            metrics.pixel_width_,
            metrics.pixel_height_,
            1,
            stencil_,
            GrGLFramebufferInfo{0, kRgba8});
        frame_ = SkSurfaces::WrapBackendRenderTarget(
            context_.get(),
            target,
            kBottomLeft_GrSurfaceOrigin,
            kRGBA_8888_SkColorType,
            SkColorSpace::MakeSRGB(),
            nullptr);
        valid_ = static_cast<bool>(frame_);
        return frame_;
    }

    /**
     * @brief Flush Skia and present the EGL swap chain without CPU staging.
     * @param surface Current frame surface.
     * @return True when ANGLE accepted the swap.
     */
    [[nodiscard]] bool Present(SkSurface& surface) override {
        context_->flushAndSubmit(&surface);
#if defined(XOS_UI_VIDEO_EGL)
        if (video_ && !context_->abandoned()) {
            video_->Collect();
        }
#endif
        int width = 0, height = 0;
        valid_ = !context_->abandoned() && api_.query_surface_(display_, surface_, WIDTH, &width) &&
                 api_.query_surface_(display_, surface_, HEIGHT, &height);
        if (!valid_ || width != surface.width() || height != surface.height()) {
            return false;
        }
        valid_ = api_.swap_buffers_(display_, surface_);
        if (valid_) {
            ValidateRect(drawable_, nullptr);
        }
        return valid_;
    }

    /**
     * @brief Restore the EGL API and bindings that were current before this paint.
     */
    void Finish() noexcept override {
        if (bound_) {
            api_.make_current_(
                previous_display_ ? previous_display_ : display_,
                previous_draw_,
                previous_read_,
                previous_context_);
            api_.bind_api_(previous_api_);
            bound_ = false;
        }
    }

private:

    /**
     * @brief Create an alpha-capable surface when DirectComposition is requested.
     * @return True when EGL allocated a native buffer.
     */
    bool CreateSurface() {
        const int attributes[]{DIRECT_COMPOSITION_ANGLE, 1, NONE};
        surface_ = api_.create_window_surface_(
            display_, config_, drawable_, layered_ ? attributes : nullptr);
        return surface_ != nullptr;
    }

    /**
     * @brief Capture the previous EGL bindings and make this renderer current.
     * @return True if the drawing context is current.
     */
    bool Bind() noexcept {
        if (bound_) {
            return true;
        }
        previous_api_ = api_.query_api_();
        if (!api_.bind_api_(OPENGL_ES_API)) {
            return false;
        }
        previous_display_ = api_.get_current_display_();
        previous_context_ = api_.get_current_context_();
        previous_draw_    = api_.get_current_surface_(DRAW);
        previous_read_    = api_.get_current_surface_(READ);
        bound_ = surface_ && api_.make_current_(display_, surface_, surface_, native_context_);
        if (!bound_) {
            api_.bind_api_(previous_api_);
        }
        return bound_;
    }

    /**
     * @brief Process-owned EGL runtime and hardware display cache.
     */
    Win32AngleApi& api_;

    /**
     * @brief Whether the surface requires DirectComposition alpha.
     */
    bool layered_;

    /**
     * @brief Owned presentation window below the native controls.
     */
    HWND drawable_ = nullptr;

    /**
     * @brief Shared EGL display for the selected hardware provider.
     */
    void* display_ = nullptr;

    /**
     * @brief EGL configuration used to create the context and window surface.
     */
    void* config_ = nullptr;

    /**
     * @brief Owned EGL context associated with the child drawable.
     */
    void* native_context_ = nullptr;

    /**
     * @brief Owned EGL default framebuffer used for native presentation.
     */
    void* surface_ = nullptr;

    /**
     * @brief Stencil bits advertised by the selected EGL configuration.
     */
    int stencil_ = 0;

    /**
     * @brief Ganesh context shared with cached tiles.
     */
    sk_sp<GrDirectContext> context_;
#if defined(XOS_UI_VIDEO_EGL)
    /**
     * @brief Video resources tied to this GL context.
     */
    std::unique_ptr<AngleVideoImporter> video_;
#endif

#if defined(XOS_UI_HAS_NERION)
    /**
     * @brief Embedded scene producer, retired before the native device and its window.
     */
    std::unique_ptr<NerionHost> nerion_;
#endif

    /**
     * @brief Skia wrapper of the default framebuffer for the current dimensions.
     */
    sk_sp<SkSurface> frame_;

    /**
     * @brief EGL display current before binding the renderer on this thread.
     */
    void* previous_display_ = nullptr;

    /**
     * @brief EGL context restored after drawing.
     */
    void* previous_context_ = nullptr;

    /**
     * @brief EGL draw surface restored after drawing.
     */
    void* previous_draw_ = nullptr;

    /**
     * @brief EGL read surface restored after drawing.
     */
    void* previous_read_ = nullptr;

    /**
     * @brief Client API selected by the thread before use of the renderer.
     */
    unsigned previous_api_ = OPENGL_ES_API;

    /**
     * @brief Whether the renderer holds a scoped binding.
     */
    bool bound_ = false;

    /**
     * @brief Whether EGL and Ganesh can still submit frames.
     */
    bool valid_ = false;
};

}

/**
 * @brief Probe one ANGLE provider, leaving the HWND available for the next candidate on failure.
 * @param window Live host window.
 * @param layered True to require DirectComposition alpha.
 * @param backend ANGLE hardware provider selection.
 * @return Owned renderer, or empty on unsupported hardware or runtime.
 */
std::unique_ptr<Win32GpuRenderer>
CreateAngleRenderer(HWND window, bool layered, Win32GpuBackend backend) {
    auto renderer =
        std::make_unique<AngleRenderer>(window, layered, backend == Win32GpuBackend::ANGLE_VULKAN);
    return renderer->IsValid() ? std::move(renderer) : nullptr;
}

}
