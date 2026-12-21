/**
 * @file circle.h
 * @brief Direct construction of Circle geometry.
 */

#ifndef NXR_RENDER_SCENE_PRIMITIVE_CIRCLE_H
#define NXR_RENDER_SCENE_PRIMITIVE_CIRCLE_H

#include "../geometry.h"

namespace XOS::Nerion {

/**
 * @brief Build Circle geometry directly for a scene node.
 * @details Retain the geometry with std::make_shared<CircleGeometry>() or use it by value.
 */
class CircleGeometry final : public Geometry {
public:

    /**
     * @brief Create a flat circular sector facing local +Z.
     * @param radius Positive outer radius.
     * @param segments Number of wedges, at least three.
     * @param start First angle from local +X, in radians.
     * @param length Counterclockwise sweep in radians, up to one turn.
     */
    explicit CircleGeometry(
        float    radius   = 1,
        unsigned segments = 32,
        double   start    = 0,
        double   length   = 2 * std::numbers::pi);
};

}  // namespace XOS::Nerion
#endif
