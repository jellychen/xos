/**
 * @file morph-target.h
 * @brief Named relative or absolute vertex attributes before skinning.
 */

#ifndef NXR_RENDER_SCENE_MORPH_TARGET_H
#define NXR_RENDER_SCENE_MORPH_TARGET_H

#include "../core/color.h"
#include "../core/vec3.h"

#include <string>
#include <vector>

namespace XOS::Nerion {

/**
 * @brief Blend supplied attributes in the original vertex order before skinning.
 * @details Set relative_ to false when each entry is the target attribute itself. Geometry
 * canonicalizes it to a delta at construction. Empty attributes retain the base value.
 */
struct MorphTarget {
    /**
     * @brief Optional authoring name such as "Smile".
     */
    std::string name_;

    /**
     * @brief Position deltas or absolute positions in geometry-local units.
     */
    std::vector<Vec3> positions_;

    /**
     * @brief Normal deltas or absolute normals.
     */
    std::vector<Vec3> normals_;

    /**
     * @brief Tangent XYZ deltas or absolute directions. The base handedness is retained.
     */
    std::vector<Vec3> tangents_;

    /**
     * @brief Linear RGBA target values. Use zero alpha delta for relative RGB targets.
     */
    std::vector<Color> colors_;

    /**
     * @brief Select deltas when true or complete target attribute values when false.
     */
    bool relative_{true};
};

}  // namespace XOS::Nerion
#endif
