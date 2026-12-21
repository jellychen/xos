/**
 * @file tube.h
 * @brief Direct construction of Tube geometry.
 */

#ifndef NXR_RENDER_SCENE_PRIMITIVE_TUBE_H
#define NXR_RENDER_SCENE_PRIMITIVE_TUBE_H

#include "../geometry.h"

namespace XOS::Nerion {

/**
 * @brief Build Tube geometry directly for a scene node.
 * @details Retain the geometry with std::make_shared<TubeGeometry>() or use it by value.
 */
class TubeGeometry final : public Geometry {
public:

    /**
     * @brief Sweep a circular cross section along a spatial curve.
     * @param path Callback returning a position at normalized arc length in [0, 1].
     * @param tubularSegments Number of spans along the path.
     * @param radius Positive tube radius.
     * @param radialSegments Number of cells around each cross section.
     * @param closed Join the last section to the first and distribute the seam twist.
     */
    explicit TubeGeometry(
        const std::function<Vec3(double)>& path,
        unsigned                           tubularSegments = 64,
        float                              radius          = 1,
        unsigned                           radialSegments  = 8,
        bool                               closed          = false);

    /**
     * @brief Sweep the default quadratic path from (-1, -1, 0) to (1, 1, 0).
     */
    TubeGeometry();
};

}  // namespace XOS::Nerion
#endif
