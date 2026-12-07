/**
 * @file normal-map-space.h
 * @brief Coordinate system of the sampled normal texture.
 */

#ifndef NXR_SCENE_MATERIAL_NORMAL_MAP_SPACE_H
#define NXR_SCENE_MATERIAL_NORMAL_MAP_SPACE_H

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
};

}  // namespace XOS::Nerion
#endif
