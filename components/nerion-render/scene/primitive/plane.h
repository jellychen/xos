/**
 * @file plane.h
 * @brief Direct construction of Plane geometry.
 */

#ifndef NXR_RENDER_SCENE_PRIMITIVE_PLANE_H
#define NXR_RENDER_SCENE_PRIMITIVE_PLANE_H

#include "../geometry.h"

namespace XOS::Nerion {

/**
 * @brief Build Plane geometry directly for a scene node.
 * @details Retain the geometry with std::make_shared<PlaneGeometry>() or use it by value.
 */
class PlaneGeometry final : public Geometry {
public:

    /**
     * @brief Create a centered XY rectangle with the front facing local +Z.
     * @param width Positive full width along X.
     * @param height Positive full height along Y.
     */
    explicit PlaneGeometry(float width = 1, float height = 1);

    /**
     * @brief Create a segmented XY plane facing local +Z.
     * @param width Full extent along X.
     * @param height Full extent along Y.
     * @param widthSegments Number of cells along X.
     * @param heightSegments Number of cells along Y.
     */
    explicit PlaneGeometry(
        float    width,
        float    height,
        unsigned widthSegments,
        unsigned heightSegments = 1);
};

}  // namespace XOS::Nerion
#endif
