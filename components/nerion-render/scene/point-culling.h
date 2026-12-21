/**
 * @file point-culling.h
 * @brief Cull contiguous point instances while keeping the original vertex order.
 */

#ifndef NXR_RENDER_SCENE_POINT_CULLING_H
#define NXR_RENDER_SCENE_POINT_CULLING_H

#include "../core/matrix.h"
#include "../core/pixel-size.h"
#include "draw-range.h"

#include <optional>
#include <vector>

namespace XOS::Nerion {
class Geometry;
}

namespace XOS::Nerion::Detail {

/**
 * @brief Conservative per-View culling of the projected extent of point sprites.
 */
class PointCulling final {
public:

    /**
     * @brief Store the smallest raster and largest pixel ratio used by this View's passes.
     * @param raster Componentwise minimum size of the receiving attachments.
     * @param pixelRatio Maximum number of physical pixels in one logical View unit.
     * @param perspectiveScale Half the logical View height for perspective cameras, zero otherwise.
     */
    PointCulling(PixelSize raster, float pixelRatio, float perspectiveScale) noexcept;

    /**
     * @brief Select ordered runs whose point extents can cover the receiving raster.
     * @param geometry Point cloud whose active pose does not displace its base positions.
     * @param clipFromLocal Centered camera projection of the cloud's local positions.
     * @param size Point diameter in logical pixels.
     * @param attenuate Whether the material applies perspective attenuation.
     * @param selected Contiguous authored interval captured for this submission.
     * @return Nullopt for the entire selection, an empty vector when hidden, or visible runs.
     */
    [[nodiscard]] std::optional<std::vector<DrawRange>> Select(
        const Geometry& geometry,
        const Matrix&   clipFromLocal,
        float           size,
        bool            attenuate,
        DrawRange       selected) const;

    /**
     * @brief A projected sample covers one physical pixel at any backing scale.
     */
    [[nodiscard]] float PixelDiameter() const noexcept {
        return pixel_ratio_ > 0 ? 1.0f / pixel_ratio_ : 1.0f;
    }

private:

    /**
     * @brief Minimum raster extent used by this View and its secondary passes.
     */
    PixelSize raster_;

    /**
     * @brief Upper bound on the physical-to-logical pixel ratio of those rasters.
     */
    float pixel_ratio_;

    /**
     * @brief Shader's perspective point-size scale, or zero to use fixed diameters.
     */
    float perspective_scale_;
};

}  // namespace XOS::Nerion::Detail
#endif
