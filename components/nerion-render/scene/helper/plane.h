/**
 * @file plane.h
 * @brief Display a mathematical plane as a translucent square with diagonals.
 */

#ifndef NXR_RENDER_SCENE_HELPER_PLANE_H
#define NXR_RENDER_SCENE_HELPER_PLANE_H

#include "../../renderable/line.h"
#include "../../core/spatial/plane.h"

namespace XOS::Nerion {

/**
 * @brief Display a mathematical plane as a translucent square with diagonals.
 * @details Attach to a Scene with CreateChild<PlaneHelper>().
 */
class PlaneHelper final : public Line {
public:

    /**
     * @brief Place the square at the point on the plane closest to the origin.
     * @param plane Normalized equation in parent space.
     * @param size Side length.
     * @param color Edge and surface tint.
     */
    explicit PlaneHelper(const Plane& plane, float size = 1, Color color = {1, 1, 0});

    /**
     * @brief Reorient the square after an equation edit.
     * @param plane Replacement plane in parent space.
     */
    void Update(const Plane& plane);
};

}  // namespace XOS::Nerion
#endif
