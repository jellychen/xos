/**
 * @file normal-map-space.h
 * @brief Coordinate system of the sampled normal texture.
 */

#ifndef NXR_RENDER_SCENE_MATERIAL_NORMAL_MAP_SPACE_H
#define NXR_RENDER_SCENE_MATERIAL_NORMAL_MAP_SPACE_H

namespace XOS::Nerion {

/**
 * @brief Select the space represented by the normal map's XYZ components.
 */
enum class NormalMapSpace {
    /**
     * @brief Use the vertex tangent frame. This is the glTF normal texture convention.
     */
    TANGENT,

    /**
     * @brief Use the mesh's object space and transform the sample with the normal matrix.
     */
    OBJECT,

    /**
     * @brief Graph tangent map. The X strength also controls interpolation of Z.
     */
    TANGENT_STRENGTH,

    /**
     * @brief Packed UV height partials converted into a world-space surface gradient.
     */
    HEIGHT_GRADIENT,
};

}  // namespace XOS::Nerion
#endif
