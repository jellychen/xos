/**
 * @file octahedron.h
 * @brief Direct construction of Octahedron geometry.
 */

#ifndef NXR_RENDER_SCENE_PRIMITIVE_OCTAHEDRON_H
#define NXR_RENDER_SCENE_PRIMITIVE_OCTAHEDRON_H

#include "../geometry.h"

namespace XOS::Nerion {

/**
 * @brief Build Octahedron geometry directly for a scene node.
 * @details Retain the geometry with std::make_shared<OctahedronGeometry>() or use it by value.
 */
class OctahedronGeometry final : public Geometry {
public:

    /**
     * @brief Create an octahedron centered at the origin.
     * @param radius Positive vertex radius.
     * @param detail Optional projected subdivisions.
     */
    explicit OctahedronGeometry(float radius = 1, unsigned detail = 0);
};

}  // namespace XOS::Nerion
#endif
