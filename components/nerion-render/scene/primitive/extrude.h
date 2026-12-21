/**
 * @file extrude.h
 * @brief Direct construction of Extrude geometry.
 */

#ifndef NXR_RENDER_SCENE_PRIMITIVE_EXTRUDE_H
#define NXR_RENDER_SCENE_PRIMITIVE_EXTRUDE_H

#include "../geometry.h"

namespace XOS::Nerion {

/**
 * @brief Build Extrude geometry directly for a scene node.
 * @details Retain the geometry with std::make_shared<ExtrudeGeometry>() or use it by value.
 */
class ExtrudeGeometry final : public Geometry {
public:

    /**
     * @brief Extrude an XY contour and optional holes into a capped solid.
     * @param contour Outer polygon in local XY coordinates.
     * @param options Depth, bevel, steps and optional path.
     * @param holes Interior contours.
     */
    explicit ExtrudeGeometry(
        std::span<const Vec2>              contour,
        const ExtrudeOptions&              options = {},
        std::span<const std::vector<Vec2>> holes   = {});

    /**
     * @brief Extrude the default centered square with one unit of depth and rounded bevels.
     */
    ExtrudeGeometry();
};

}  // namespace XOS::Nerion
#endif
