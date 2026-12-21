/**
 * @file geometry-group.h
 * @brief Connect a source interval of shared geometry to a mesh material slot.
 */

#ifndef NXR_RENDER_SCENE_GEOMETRY_GROUP_H
#define NXR_RENDER_SCENE_GEOMETRY_GROUP_H

#include "draw-range.h"

namespace XOS::Nerion {

/**
 * @brief Select one material for the indices or vertices of a triangle submesh.
 */
struct GeometryGroup {
    /**
     * @brief Authored element interval before intersection with the geometry's draw range.
     */
    DrawRange range_;

    /**
     * @brief Index of the material shared by this group's triangles.
     */
    std::uint32_t material_index_{};
};

}  // namespace XOS::Nerion
#endif
