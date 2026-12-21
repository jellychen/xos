/**
 * @file capsule.h
 * @brief Direct construction of Capsule geometry.
 */

#ifndef NXR_RENDER_SCENE_PRIMITIVE_CAPSULE_H
#define NXR_RENDER_SCENE_PRIMITIVE_CAPSULE_H

#include "../geometry.h"

namespace XOS::Nerion {

/**
 * @brief Build Capsule geometry directly for a scene node.
 * @details Retain the geometry with std::make_shared<CapsuleGeometry>() or use it by value.
 */
class CapsuleGeometry final : public Geometry {
public:

    /**
     * @brief Create a cylinder with hemisphere ends along local Y.
     * @param radius Positive common radius of the ends and cylinder.
     * @param height Length of the straight section between the hemisphere centers.
     * @param capSegments Number of latitude cells on each hemisphere.
     * @param radialSegments Number of angular segments, at least three.
     * @param heightSegments Number of cells along the straight section.
     */
    explicit CapsuleGeometry(
        float    radius         = 1,
        float    height         = 1,
        unsigned capSegments    = 4,
        unsigned radialSegments = 8,
        unsigned heightSegments = 1);
};

}  // namespace XOS::Nerion
#endif
