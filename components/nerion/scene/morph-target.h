/**
 * @file morph-target.h
 * @brief Relative vertex displacements for a geometry's named morph target.
 */

#ifndef NXR_SCENE_MORPH_TARGET_H
#define NXR_SCENE_MORPH_TARGET_H

#include "../core/color.h"
#include "../core/vec3.h"

#include <string>
#include <vector>

namespace XOS::Nerion {

/**
 * @brief Add any supplied attribute delta to the base vertex before skinning.
 * Each nonempty array uses the same vertex order as its Geometry.
 */
struct MorphTarget {
    /**
     * @brief Optional authoring name such as "Smile".
     */
    std::string name_;

    /**
     * @brief Position displacements in local units.
     */
    std::vector<Vec3> positions_;

    /**
     * @brief Normal deltas.
     */
    std::vector<Vec3> normals_;

    /**
     * @brief Tangent XYZ deltas. The base tangent's handedness is retained.
     */
    std::vector<Vec3> tangents_;

    /**
     * @brief Linear RGBA deltas for point geometry, with zero alpha for RGB targets.
     */
    std::vector<Color> colors_;
};

}  // namespace XOS::Nerion
#endif
