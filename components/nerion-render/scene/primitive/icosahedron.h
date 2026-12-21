/**
 * @file icosahedron.h
 * @brief Direct construction of Icosahedron geometry.
 */

#ifndef NXR_RENDER_SCENE_PRIMITIVE_ICOSAHEDRON_H
#define NXR_RENDER_SCENE_PRIMITIVE_ICOSAHEDRON_H

#include "../geometry.h"

namespace XOS::Nerion {

/**
 * @brief Build Icosahedron geometry directly for a scene node.
 * @details Retain the geometry with std::make_shared<IcosahedronGeometry>() or use it by value.
 */
class IcosahedronGeometry final : public Geometry {
public:

    /**
     * @brief Create an icosahedron centered at the origin.
     * @param radius Positive vertex radius.
     * @param detail Optional projected subdivisions.
     */
    explicit IcosahedronGeometry(float radius = 1, unsigned detail = 0);
};

}  // namespace XOS::Nerion
#endif
