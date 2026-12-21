/**
 * @file side.h
 * @brief Select which geometric faces a material draws.
 */

#ifndef NXR_RENDER_SCENE_MATERIAL_SIDE_H
#define NXR_RENDER_SCENE_MATERIAL_SIDE_H

#include <cstdint>

namespace XOS::Nerion {

/**
 * @brief Choose the faces retained after correcting winding for a mirrored model transform.
 */
enum class MaterialSide : std::uint8_t {
    /**
     * @brief Rasterize front-facing triangles and cull their back faces.
     */
    FRONT,
    /**
     * @brief Rasterize back-facing triangles and shade them with the reversed surface normals.
     */
    BACK,
    /**
     * @brief Rasterize both sides of each triangle.
     */
    DOUBLE,
};

}  // namespace XOS::Nerion
#endif
