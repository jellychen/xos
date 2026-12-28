/**
 * @file view-image.h
 * @brief Records the last submitted native image of a View on one renderer.
 */

#ifndef NXR_COMPOSITOR_VIEW_IMAGE_H
#define NXR_COMPOSITOR_VIEW_IMAGE_H

#include "../adapter/frame-target.h"
#include "../adapter/pass/coordinate-pass.h"
#include "../postprocess/pass/depth-projection.h"
#include "../postprocess/pass/indirect-history.h"
#include "../postprocess/pass/reflection-history.h"
#include "../postprocess/pass/outline-mask.h"
#include "../postprocess/pass/occlusion-guide.h"
#include "../postprocess/pass/taa-history.h"
#include "../scene/lod-history.h"

#include <cstdint>
#include <optional>

namespace XOS::Nerion::Detail {

/**
 * @brief The renderer-local image and raster extent of one View.
 */
struct ViewImage {
    /**
     * @brief Published attachment, empty until this View gets its first update.
     */
    FrameTarget target_;

    /**
     * @brief Whether this image already includes the full-screen scene background.
     */
    bool includes_backdrop_{};

    /**
     * @brief Physical pixels per layout unit when the image was painted.
     */
    float pixel_ratio_{1};

    /**
     * @brief Arranged extent, including groups composed directly from their children.
     */
    PixelSize layout_size_;

    /**
     * @brief Projection used for the last 3D paint, empty for a non-scene image.
     */
    std::optional<DepthProjection> projection_{};

    /**
     * @brief Accepted LOD selections from the same scene paint as this image.
     */
    LodHistory lod_history_{};

    /**
     * @brief Optional static-shot accumulation published together with this View.
     */
    std::optional<TaaHistory> taa_;

    /**
     * @brief Diffuse irradiance history committed with the last accepted View update.
     */
    std::optional<IndirectHistory> indirect_;

    /**
     * @brief Last accepted reprojectable specular correction atlas.
     */
    std::optional<ReflectionHistory> reflection_;

    /**
     * @brief Geometry masks retained with the camera and scene snapshot that produced this image.
     */
    std::vector<OutlineMask> outline_masks_;

    /**
     * @brief Local camera and stroke snapshots paired with this paint's retained depth.
     */
    std::vector<CoordinatePass> coordinates_;

    /**
     * @brief Premultiplied object contours composited after this View's scene effects.
     */
    std::optional<FrameTarget> object_outline_;

    /**
     * @brief Centered mesh and receiver guides for the View's occlusion and reflection passes.
     */
    std::optional<OcclusionGuide> occlusion_guide_;

    /**
     * @brief Pixels per logical point in the retained raster, before upscaling for composition.
     */
    std::optional<float> raster_ratio_;

    // Captured before invoking the painter and published only on successful submission.
    // Integer translations and parent clips change composition without changing local pixels.
    struct SkiaPaint {
        std::uint64_t revision_;
        float origin_x_, origin_y_, width_, height_;
        bool operator==(const SkiaPaint&) const = default;
    };
    std::optional<SkiaPaint> skia_paint_;
};

}  // namespace XOS::Nerion::Detail
#endif
