/**
 * @file canvas-layer.h
 * @brief Retains a Skia image on the current window's rendering device.
 */

#ifndef NXR_UI_RENDERER_CANVAS_LAYER_H
#define NXR_UI_RENDERER_CANVAS_LAYER_H

#include "canvas-layer-batch.h"
#include "canvas-metrics.h"

#include "include/core/SkSurface.h"
#include "include/gpu/ganesh/GrDirectContext.h"

namespace XOS::UI::Detail {

/**
 * @brief Owns an offscreen surface and its immutable compositing snapshot.
 */
class CanvasLayer final {
public:

    /**
     * @brief Use the default initial state of the canvas layer.
     */
    CanvasLayer() = default;

    /**
     * @brief Release the resources retained by the canvas layer instance.
     */
    ~CanvasLayer();

    /**
     * @brief Prevent copying of the canvas layer instance.
     */
    CanvasLayer(const CanvasLayer&) = delete;

    /**
     * @brief Disallow assignment to preserve instance identity.
     */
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

    /**
     * @brief Match immutable vector content to a reusable resolution within the shared byte budget.
     * @param drawing Drawing.
     * @param logicalSize Logical size.
     * @return Status of the backing at the requested scale.
     */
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

    /**
     * @brief Reconcile backing dimensions with the current paint transform.
     * @param drawing Drawing.
     * @param metrics Dimensions and pixel scale of the target.
     * @param bytes Size in bytes.
     * @return Status of the layer backing after the metrics change.
     */
    Status PrepareMetrics(SkCanvas& drawing, const CanvasMetrics& metrics, std::size_t bytes = 0);

    /**
     * @brief Only scalable, opportunistic layers participate in the shared budget.
     */
    std::size_t scaled_bytes_ = 0;

    /**
     * @brief Surface allocated by the window's rendering backend.
     */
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
