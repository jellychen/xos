/**
 * @file skin-vertex.h
 * @brief Four joint influences for a vertex in a skinned geometry stream.
 */

#ifndef NXR_RENDER_SCENE_SKIN_VERTEX_H
#define NXR_RENDER_SCENE_SKIN_VERTEX_H

#include <array>

namespace XOS::Nerion {

/**
 * @brief Store exact joint indices and normalized blend weights in GPU attribute order.
 */
struct SkinVertex {
    /**
     * @brief Largest weight-sum error for which the shadow planner can prove a convex bound.
     */
    static constexpr double weight_sum_tolerance_ = 1e-5;

    /**
     * @brief Indices into the mesh's bound joint palette.
     */
    std::array<float, 4> joints_{};

    /**
     * @brief Influence of each corresponding joint, summing to one.
     */
    std::array<float, 4> weights_{};
};

}  // namespace XOS::Nerion
#endif
