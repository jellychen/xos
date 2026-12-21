/**
 * @file tetrahedron.h
 * @brief Direct construction of Tetrahedron geometry.
 */

#ifndef NXR_RENDER_SCENE_PRIMITIVE_TETRAHEDRON_H
#define NXR_RENDER_SCENE_PRIMITIVE_TETRAHEDRON_H

#include "../geometry.h"

namespace XOS::Nerion {

/**
 * @brief Build Tetrahedron geometry directly for a scene node.
 * @details Retain the geometry with std::make_shared<TetrahedronGeometry>() or use it by value.
 */
class TetrahedronGeometry final : public Geometry {
public:

    /**
     * @brief Create a tetrahedron centered at the origin.
     * @param radius Positive vertex radius.
     * @param detail Optional projected subdivisions.
     */
    explicit TetrahedronGeometry(float radius = 1, unsigned detail = 0);
};

}  // namespace XOS::Nerion
#endif
