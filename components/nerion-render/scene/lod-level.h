/**
 * @file lod-level.h
 * @brief One camera-distance alternative in an LOD scene node.
 */

#ifndef NXR_RENDER_SCENE_LOD_LEVEL_H
#define NXR_RENDER_SCENE_LOD_LEVEL_H

namespace XOS::Nerion {

class Object3D;

/**
 * @brief Read one alternative through LOD::Levels while its parent remains unedited.
 */
struct LodLevel {
    /**
     * @brief Child borrowed from the owning LOD's Object3D child list.
     */
    Object3D* object_;

    /**
     * @brief Minimum zoom-adjusted distance in world units.
     */
    float distance_;

    /**
     * @brief Fraction of the distance by which the return threshold is lowered.
     */
    float hysteresis_;
};

}  // namespace XOS::Nerion
#endif
