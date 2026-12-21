/**
 * @file polyhedron.h
 * @brief Direct construction of Polyhedron geometry.
 */

#ifndef NXR_RENDER_SCENE_PRIMITIVE_POLYHEDRON_H
#define NXR_RENDER_SCENE_PRIMITIVE_POLYHEDRON_H

#include "../geometry.h"

namespace XOS::Nerion {

/**
 * @brief Build Polyhedron geometry directly for a scene node.
 * @details Retain the geometry with std::make_shared<PolyhedronGeometry>() or use it by value.
 */
class PolyhedronGeometry final : public Geometry {
public:

    /**
     * @brief Subdivide a polyhedron and project its vertices to the given radius.
     * @param vertices Polyhedron corners with nonzero directions from the origin.
     * @param indices Complete outward-facing triangles in the input vertex order.
     * @param radius Positive distance to the projected surface.
     * @param detail Number of subdivisions per edge minus one.
     */
    explicit PolyhedronGeometry(
        std::span<const Vec3>          vertices,
        std::span<const std::uint32_t> indices,
        float                          radius = 1,
        unsigned                       detail = 0);
};

}  // namespace XOS::Nerion
#endif
