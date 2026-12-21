/**
 * @file depth-packing.h
 * @brief Output layouts for the normalized depth of a mesh fragment.
 */

#ifndef NXR_RENDER_SCENE_MATERIAL_DEPTH_PACKING_H
#define NXR_RENDER_SCENE_MATERIAL_DEPTH_PACKING_H

namespace XOS::Nerion {

/**
 * @brief Choose a grayscale preview or a byte-packed depth payload.
 */
enum class DepthPacking {
    /**
     * @brief Invert depth to show white at the near plane and black at the far plane.
     */
    BASIC = 1,

    /**
     * @brief Store near-to-far depth in red and green. Blue is zero and alpha is one.
     */
    RG,

    /**
     * @brief Store near-to-far depth in RGB. Alpha is one.
     */
    RGB,

    /**
     * @brief Store near-to-far depth in all four channels, including alpha.
     */
    RGBA
};

}  // namespace XOS::Nerion
#endif
