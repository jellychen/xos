/**
 * @file vec2.h
 * @brief Pair of coordinates. Vertex UVs use the image's top-left as the origin.
 */

#ifndef NXR_RENDER_CORE_VEC2_H
#define NXR_RENDER_CORE_VEC2_H

namespace XOS::Nerion {

/**
 * @brief Pair of coordinates. Vertex UVs use the image's top-left as the origin.
 */
struct Vec2 {
    /**
     * @brief First coordinate, or horizontal texture coordinate.
     */
    float x_{};

    /**
     * @brief Second coordinate, or vertical texture coordinate.
     */
    float y_{};
};

}  // namespace XOS::Nerion
#endif
