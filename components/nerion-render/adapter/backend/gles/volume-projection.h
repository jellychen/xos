/**
 * @file volume-projection.h
 * @brief Retain one stationary opaque field's color and hit depth in a GLES context.
 */
#ifndef NXR_RENDER_GLES_VOLUME_PROJECTION_H
#define NXR_RENDER_GLES_VOLUME_PROJECTION_H

#include "../../scene-raster-uniforms.h"
#include "../../volume-draw.h"
#include "render-target.h"

#include <cstring>

namespace XOS::Nerion::Detail {

/**
 * @brief Keep one candidate without retaining the scene or the grid after the last submission.
 */
struct GlesVolumeProjection {
    /**
     * @brief Last draw index is a hint only. Confirm the packet and projection before reuse.
     */
    std::size_t                     index_{std::size_t(-1)};
    std::weak_ptr<const VolumeDraw> owner_;

    /**
     * @brief Capture viewport, camera jitter, fog, clipping, dimensions and working format.
     */
    Matrix              clip_{1};
    SceneRasterUniforms raster_{};
    PixelSize           size_{};
    bool                hdr_{};

    /**
     * @brief Context-owned color and depth. Set valid only after a complete successful trace.
     */
    GlesRenderTarget target_{};
    bool             valid_{};

    /**
     * @brief Reject a changed camera, transfer function, grid, clipping plane or target.
     * @param packet Immutable scalar submission.
     * @param clip Current node-to-clip matrix.
     * @param raster Scene fog and clipping controls.
     * @param size Target extent in physical pixels.
     * @param hdr Whether the target uses half-float color.
     * @return True if the same projection was already requested.
     */
    [[nodiscard]] bool Matches(
        const std::shared_ptr<const VolumeDraw>& packet,
        const Matrix&                            clip,
        const SceneRasterUniforms&               raster,
        PixelSize                                size,
        bool                                     hdr) const {
        return packet && owner_.lock() == packet && clip_ == clip && size_ == size && hdr_ == hdr &&
               std::memcmp(&raster_, &raster, sizeof(raster)) == 0;
    }
};

}  // namespace XOS::Nerion::Detail
#endif
