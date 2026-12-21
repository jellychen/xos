/**
 * @file metal-renderer.h
 * @brief Adapts AppKit Metal drawables to Skia Ganesh.
 */

#ifndef NXR_UI_BACKEND_PLATFORM_MACOS_METAL_RENDERER_H
#define NXR_UI_BACKEND_PLATFORM_MACOS_METAL_RENDERER_H

#include "renderer/nerion-host.h"

#include "backend/window-metrics.h"

#include "include/core/SkSurface.h"
#include "include/gpu/ganesh/GrDirectContext.h"

#include <memory>
#include <optional>

#import <QuartzCore/CAMetalLayer.h>

@protocol MTLCommandQueue;
@protocol MTLTexture;
@protocol MTLCommandBuffer;

namespace XOS::UI {
class Window;
}

namespace XOS::UI::Detail {

class MetalVideoImporter;

/**
 * @brief Renders and presents on one ordered Metal command queue.
 */
class MetalRenderer final {
public:

    /** Normal frames, deferrable mouse tracking, and geometry AppKit has already committed. */
    enum class Presentation { ASYNC, RETAINED, TRANSACTION, FULLSCREEN };

    /** Keep a temporary CPU image visible until the next matching Metal frame. */
    void ShowRaster() noexcept;

    /**
     * @brief Create a Metal backing layer when a GPU and Ganesh context are available.
     * @param opaque True when the layer may discard the drawable alpha during composition.
     */
    explicit MetalRenderer(bool opaque);

    /**
     * @brief Retire the Skia device and any drawable held by the window.
     */
    ~MetalRenderer();

    /**
     * @brief Check whether the GPU renderer can still accept work.
     * @return True when Metal and Skia are available and no terminal error has occurred.
     */
    [[nodiscard]] bool IsValid() const noexcept;

    /**
     * @brief Insert the drawable below native subviews of the AppKit backing layer.
     * @param parent AppKit-owned layer that remains installed during GPU retirement.
     */
    void Attach(CALayer* parent);

    /**
     * @brief Resize the visible Metal layer and its next drawable with the native view.
     * @param metrics Current physical dimensions and backing scale.
     * @param bounds Current native view bounds in logical points.
     */
    void UpdateGeometry(WindowMetrics metrics, CGRect bounds) noexcept;

    /**
     * @brief Wrap the next display texture in a Skia GPU render target.
     * @param metrics Desired drawable size and scale.
     * @param bounds Current AppKit content bounds in logical coordinates.
     * @param presentation How the compositor must pair this frame with native geometry.
     * @return Surface for one frame, or empty while no drawable is available.
     */
    [[nodiscard]] sk_sp<SkSurface> Acquire(WindowMetrics metrics, CGRect bounds, Presentation presentation);

    /**
     * @brief Flush Skia drawing and present the same texture on the shared queue.
     * @param surface Completed Skia frame.
     * @param owner Weak window used to report asynchronous submission errors on the main thread.
     * @param initial Metrics when the drawable should reveal the native window.
     * @return True when submitted to Metal.
     */
    [[nodiscard]] bool
    Present(SkSurface& surface, std::weak_ptr<Window> owner, std::optional<WindowMetrics> initial);

    /**
     * @brief Drop the drawable after any frame scope, including a superseded paint.
     */
    void Finish() noexcept;

    /** Warm the drawable pool only when an animated window is leaving resize mode. */
    void PrepareAnimatedDrawable() noexcept;

    /**
     * @brief Make future paints retire this renderer after an asynchronous command error.
     */
    void Invalidate() noexcept;

private:

    /**
     * @brief Retain at most one outstanding display texture request across native ticks.
     */
    struct DrawableRequest;
    std::shared_ptr<DrawableRequest> request_;
    void BeginDrawableRequest() noexcept;

    /**
     * @brief Obtain a drawable without keeping an AppKit transaction open while the pool is busy.
     * @param metrics Pixel dimensions expected by the current frame.
     * @return A ready drawable or nil when a later display tick must retry.
     */
    [[nodiscard]] id<CAMetalDrawable> NextDrawable(WindowMetrics metrics);

    /**
     * @brief Metal backing layer supplying display textures for this window.
     */
    CAMetalLayer* layer_ = nil;

    /**
     * @brief Shared submission queue for Skia and drawable presentation.
     */
    id<MTLCommandQueue> queue_ = nil;

    /**
     * @brief Ganesh device for both the window and its cached tile textures.
     */
    sk_sp<GrDirectContext> context_;

#if defined(XOS_UI_HAS_VIDEO)
    std::unique_ptr<MetalVideoImporter> video_;  ///< Device-local import cache for video planes.
#endif

#if defined(XOS_UI_HAS_NERION)
    /**
     * @brief Embedded scene producer, retired before the native device and its window.
     */
    std::unique_ptr<NerionHost> nerion_;
#endif

    /**
     * @brief Drawable acquired during the current native paint pass.
     */
    id<CAMetalDrawable> drawable_ = nil;

    /**
     * @brief During resize, publish an immutable Metal texture as layer contents in
     * the same transaction as the window geometry. No CPU readback is involved.
     */
    id<MTLTexture> resize_texture_ = nil;

    /** @brief Allocate a shareable render target for one viewport size. */
    [[nodiscard]] id<MTLTexture> ResizeTexture(WindowMetrics metrics) const;

    /** @brief Publish the ready surface, retaining the previous one on timeout. */
    [[nodiscard]] bool PresentResize(id<MTLCommandBuffer> commands);

    /**
     * @brief Whether a rendering or submission error calls for raster recovery.
     */
    bool failed_ = false;

    /** Switch to transaction scheduling after an over-budget resize instead of retrying the same fence. */
    bool missed_resize_ = false;
    bool verify_recovery_ = false;  ///< Check the first drawable after pool starvation.
    bool retain_recovery_ = false;  ///< Publish completed pixels after a skipped recovery drawable.
    bool fullscreen_ = false;  ///< Keep completed pixels on the parent during a Space change.
    std::uint64_t submission_ = 0;  ///< Ignore completion notifications for superseded drawables.
    int schedule_budget_ms_ = 8;  ///< One output interval for geometry, capped for responsiveness.
};

}

#endif
