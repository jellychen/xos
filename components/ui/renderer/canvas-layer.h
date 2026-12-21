/**
 * @file canvas-layer.h
 * @brief Retains a Skia image on the current window's rendering device.
 */

#ifndef NXR_UI_RENDERER_CANVAS_LAYER_H
#define NXR_UI_RENDERER_CANVAS_LAYER_H

#include "canvas-metrics.h"

#include "include/core/SkSurface.h"
#include "include/gpu/ganesh/GrDirectContext.h"

namespace XOS::UI::Detail {

/**
 * @brief Limit pending GPU layer writes within a single scene paint.
 * @details A nested window paint owns its own counter, even on the same thread.
 */
class CanvasLayerBatch final {
public:
    explicit CanvasLayerBatch(GrRecordingContext* context) noexcept
        : context_(GrAsDirectContext(context)), previous_(current_) {
        current_ = this;
    }

    ~CanvasLayerBatch() { current_ = previous_; }

    CanvasLayerBatch(const CanvasLayerBatch&) = delete;
    CanvasLayerBatch& operator=(const CanvasLayerBatch&) = delete;

    /** @brief Finish a bounded set of dependent draws without waiting for the GPU. */
    static void DidUpdate(GrRecordingContext* context) {
        // Ganesh sorts live resource intervals when it flushes. Recording tens of
        // thousands of independently retained layers at once makes that sort quadratic.
        constexpr unsigned kMaxUpdates = 1024;
        auto* batch = current_;
        if (context && batch && batch->context_ == context && ++batch->updates_ == kMaxUpdates) {
            batch->updates_ = 0;
            batch->context_->flush();
        }
    }

private:
    GrDirectContext*  context_;
    CanvasLayerBatch* previous_;
    unsigned          updates_ = 0;
    inline static thread_local CanvasLayerBatch* current_ = nullptr;
};

/**
 * @brief Owns an offscreen surface and its immutable compositing snapshot.
 */
class CanvasLayer final {
public:
    CanvasLayer() = default;
    ~CanvasLayer();
    CanvasLayer(const CanvasLayer&) = delete;
    CanvasLayer& operator=(const CanvasLayer&) = delete;

    /**
     * @brief Result of matching the surface to the live paint target.
     */
    enum class Status {
        /**
         * @brief The backing surface could not be allocated.
         */
        UNAVAILABLE,

        /**
         * @brief Existing pixels remain valid on the current device.
         */
        RETAINED,

        /**
         * @brief A new backing surface needs its content redrawn.
         */
        CREATED,
    };

    /**
     * @brief Match logical geometry, pixel density, color configuration and device.
     * @param drawing Active paint canvas, including a possible tile recorder.
     * @param bounds Local logical viewport.
     * @return The current backing surface's status.
     */
    [[nodiscard]] Status Prepare(SkCanvas& drawing, const SkRect& bounds);

    /** Match immutable vector content to a reusable resolution within the shared byte budget. */
    [[nodiscard]] Status PrepareScaled(SkCanvas& drawing, SkSize logicalSize);

    /**
     * @brief Release the old snapshot and expose the surface in physical pixels.
     * @return Borrowed surface canvas, valid until the layer is recreated or reset.
     * @pre Prepare succeeded.
     */
    [[nodiscard]] SkCanvas& BeginUpdate() noexcept;

    /**
     * @brief Borrow the geometry used for the current surface.
     * @return Current layer parameters.
     */
    [[nodiscard]] const CanvasMetrics& GetMetrics() const noexcept;

    /**
     * @brief Composite the current snapshot and create it only after pixel changes.
     * @param drawing Active scene canvas.
     * @param bounds Destination in scene-local logical pixels.
     */
    void Paint(SkCanvas& drawing, const SkRect& bounds);

    /**
     * @brief Release the surface and its cached snapshot.
     */
    void Reset() noexcept;

private:

    Status PrepareMetrics(SkCanvas& drawing, const CanvasMetrics& metrics, std::size_t bytes = 0);

    /** Only scalable, opportunistic layers participate in the shared budget. */
    std::size_t scaled_bytes_ = 0;

    /** Surface allocated by the window's rendering backend. */
    sk_sp<SkSurface> surface_;

    /**
     * @brief Immutable image that can also be retained by recorded tile pictures.
     */
    sk_sp<SkImage> image_;

    /**
     * @brief Geometry represented by the surface.
     */
    CanvasMetrics metrics_;

    /**
     * @brief GPU context identity, or invalid for raster.
     */
    GrDirectContext::DirectContextID device_;
};

}

#endif
