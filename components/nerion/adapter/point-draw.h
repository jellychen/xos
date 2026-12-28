/**
 * @file point-draw.h
 * @brief Submission snapshot of the extra settings used by a point cloud.
 */

#ifndef NXR_ADAPTER_POINT_DRAW_H
#define NXR_ADAPTER_POINT_DRAW_H

#include <memory>

namespace XOS::Nerion {

class Texture;

namespace Detail {

struct VolumeDraw;

/**
 * @brief Point controls independent of the common material tint and color map.
 */
struct PointDraw {
    /**
     * @brief Size in logical pixels before perspective attenuation.
     */
    float size_{1};

    /**
     * @brief Discard coverage below this cutoff.
     */
    float alpha_test_{};

    /**
     * @brief Per-instance options for coverage, rasterization and optional vertex colors.
     */
    bool attenuate_{};
    bool vertex_colors_{};
    bool depth_write_{true};

    /**
     * @brief Keep the quad topology regardless of the target's native point support.
     */
    bool force_quads_{};

    /**
     * @brief Render an antialiased disk and prefer depth sampling before sprite expansion.
     */
    bool surface_marker_{};

    /**
     * @brief Extra map whose green channel multiplies coverage.
     */
    std::shared_ptr<const Texture> alpha_map_;

    /**
     * @brief An opaque scalar field can generate its samples directly on capable devices.
     */
    std::shared_ptr<const VolumeDraw> volume_;
};

}  // namespace Detail
}  // namespace XOS::Nerion
#endif
