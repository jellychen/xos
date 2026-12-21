/**
 * @file shape.h
 * @brief Direct construction of Shape geometry.
 */

#ifndef NXR_RENDER_SCENE_PRIMITIVE_SHAPE_H
#define NXR_RENDER_SCENE_PRIMITIVE_SHAPE_H

#include "../geometry.h"

namespace XOS::Nerion {

/**
 * @brief Build Shape geometry directly for a scene node.
 * @details Retain the geometry with std::make_shared<ShapeGeometry>() or use it by value.
 */
class ShapeGeometry final : public Geometry {
public:

    /**
     * @brief Fill an XY contour with optional holes and a +Z normal.
     * @param contour Outer polygon. Closing repetition of the first point is optional.
     * @param holes Interior contours. Either winding is accepted for every contour.
     */
    explicit ShapeGeometry(
        std::span<const Vec2>              contour,
        std::span<const std::vector<Vec2>> holes = {});

    /**
     * @brief Create the default centered triangular shape.
     */
    ShapeGeometry();
};

}  // namespace XOS::Nerion
#endif
