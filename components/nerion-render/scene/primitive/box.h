/**
 * @file box.h
 * @brief Direct construction of Box geometry.
 */

#ifndef NXR_RENDER_SCENE_PRIMITIVE_BOX_H
#define NXR_RENDER_SCENE_PRIMITIVE_BOX_H

#include "../geometry.h"

namespace XOS::Nerion {

/**
 * @brief Build Box geometry directly for a scene node.
 * @details Retain the geometry with std::make_shared<BoxGeometry>() or use it by value.
 */
class BoxGeometry final : public Geometry {
public:

    /**
     * @brief Create a box centered at the origin with one UV rectangle per face.
     * @param width Full extent along X.
     * @param height Full extent along Y.
     * @param depth Full extent along Z.
     */
    explicit BoxGeometry(float width = 1.0f, float height = 1.0f, float depth = 1.0f);

    /**
     * @brief Create a segmented box with the usual six material groups.
     * @param width Full extent along X.
     * @param height Full extent along Y.
     * @param depth Full extent along Z.
     * @param widthSegments Number of subdivisions along X.
     * @param heightSegments Number of subdivisions along Y.
     * @param depthSegments Number of subdivisions along Z.
     */
    explicit BoxGeometry(
        float    width,
        float    height,
        float    depth,
        unsigned widthSegments,
        unsigned heightSegments = 1,
        unsigned depthSegments  = 1);
};

}  // namespace XOS::Nerion
#endif
