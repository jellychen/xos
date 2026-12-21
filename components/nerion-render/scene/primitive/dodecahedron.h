/**
 * @file dodecahedron.h
 * @brief Direct construction of Dodecahedron geometry.
 */

#ifndef NXR_RENDER_SCENE_PRIMITIVE_DODECAHEDRON_H
#define NXR_RENDER_SCENE_PRIMITIVE_DODECAHEDRON_H

#include "../geometry.h"

namespace XOS::Nerion {

/**
 * @brief Build Dodecahedron geometry directly for a scene node.
 * @details Retain the geometry with std::make_shared<DodecahedronGeometry>() or use it by value.
 */
class DodecahedronGeometry final : public Geometry {
public:

    /**
     * @brief Create a dodecahedron centered at the origin.
     * @param radius Positive vertex radius.
     * @param detail Optional projected subdivisions of the triangular faces.
     */
    explicit DodecahedronGeometry(float radius = 1, unsigned detail = 0);
};

}  // namespace XOS::Nerion
#endif
