/**
 * @file primitive-draw.h
 * @brief Own the extra raster state for a point cloud or a wide stroke.
 */

#ifndef NXR_RENDER_ADAPTER_PRIMITIVE_DRAW_H
#define NXR_RENDER_ADAPTER_PRIMITIVE_DRAW_H

#include "../renderable/line-material.h"
#include "../scene/draw-range.h"
#include "../scene/material/surface.h"
#include "point-draw.h"

#include <variant>
#include <vector>

namespace XOS::Nerion::Detail {

/**
 * @brief Store primitive coverage with its immutable material in one allocation.
 * @details Triangle packets do not retain point or stroke state. Primitive copies share
 * both settings and visible ranges until a pass creates a new material snapshot.
 */
struct PrimitiveDraw {
    /**
     * @brief Only one primitive family supplies raster controls for a draw.
     */
    using Settings = std::variant<PointDraw, LineMaterial>;

    /**
     * @brief Common color and depth state borrowed by all native material encoders.
     */
    MeshMaterial material_;

    /**
     * @brief Point size and alpha inputs or wide-stroke geometry and coverage controls.
     */
    Settings settings_;

    /**
     * @brief Ordered visible instance ranges. Empty selects the entire authored interval.
     */
    std::vector<DrawRange> visible_;
};

}  // namespace XOS::Nerion::Detail
#endif
