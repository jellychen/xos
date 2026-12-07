/**
 * @file raster-instance.h
 * @brief Common input data and eligibility rules for native mesh instancing.
 */

#ifndef NXR_ADAPTER_RASTER_INSTANCE_H
#define NXR_ADAPTER_RASTER_INSTANCE_H

#include "clip-shift.h"
#include "draw.h"

#include <glm/gtc/matrix_inverse.hpp>

#include <algorithm>
#include <span>

namespace XOS::Nerion::Detail {

/**
 * @brief CPU-packed transforms and tint consumed in the vertex stage by native instance ID.
 */
struct RasterInstance {
    /**
     * @brief Model-to-clip transform including the selected sample's shift if supplied.
     */
    Matrix transform_;

    /**
     * @brief Model-to-world transform for shading.
     */
    Matrix model_;

    /**
     * @brief Inverse-transpose surface basis with the orientation sign in its last component.
     */
    Matrix normal_;

    /**
     * @brief Linear material RGB already multiplied by its instance color. Alpha remains uniform.
     */
    glm::vec4 tint_;
};

static_assert(sizeof(RasterInstance) == 13 * 16);

/**
 * @brief Compute the same normal transform used for individual mesh draws.
 * @param model Affine matrix whose upper-left basis defines the surface transform.
 * @return Inverse transpose with determinant sign, or a zero basis for singular transforms.
 */
[[nodiscard]] inline Matrix RasterNormalMatrix(const Matrix& model) noexcept {
    const glm::mat3 basis{model};
    const float     orientation = glm::determinant(basis);
    Matrix          normal = orientation != 0 ? Matrix{glm::inverseTranspose(basis)} : Matrix{0};
    normal[3][3]           = orientation < 0 ? -1.0f : 1.0f;
    return normal;
}

/**
 * @brief Check whether a placement can share the native forward draw's raster state.
 * @param draw Packet after per-placement frustum culling and material ordering.
 * @return True when its vertex data can be read from a compact instance buffer.
 */
[[nodiscard]] inline bool CanBatchRasterInstance(const Draw& draw) noexcept {
    // Keep depth-sorted blending and glass in forward order. Object-space normal maps read a
    // per-draw matrix in the fragment stage, and deformation uses a separate vertex stream.
    if (!draw.instance_group_ || draw.material_.Transparent() || draw.material_.Transmissive() ||
        draw.material_.Shadow() || draw.material_.SpriteSettings() || !draw.material_.DepthWrite() ||
        !draw.palette_.empty() || !draw.morph_.empty() || draw.reflection_ || draw.world_emitter_) {
        return false;
    }
    const auto* surface = draw.material_.Surface();
    return !surface || !surface->normal_map_ ||
           surface->normal_map_space_ != NormalMapSpace::OBJECT;
}

/**
 * @brief Count consecutive compatible placements in the current render range.
 * @param draws Contiguous suffix of this draw phase, beginning with the candidate.
 * @param limit Maximum number of records available for one native command.
 * @return Number of positions the backend can submit together, always at least one.
 */
[[nodiscard]] inline std::size_t RasterInstanceCount(
    std::span<const Draw> draws,
    std::size_t           limit) noexcept {
    if (draws.size() < 2 || !CanBatchRasterInstance(draws.front())) {
        return 1;
    }
    const auto& first    = draws.front();
    const bool  mirrored = glm::determinant(glm::mat3(first.model_)) < 0;
    const auto  bias     = first.DepthBias();
    // A winding change requires a new raster command even for a double-sided lit material.
    const auto  end   = std::min(draws.size(), limit);
    std::size_t count = 1;
    for (; count < end; ++count) {
        const auto& candidate = draws[count];
        if (candidate.instance_group_ != first.instance_group_ ||
            candidate.geometry_ != first.geometry_ || !CanBatchRasterInstance(candidate) ||
            candidate.material_.depth_func_ != first.material_.depth_func_ ||
            candidate.material_.color_write_ != first.material_.color_write_ ||
            candidate.DepthBias() != bias ||
            (glm::determinant(glm::mat3(candidate.model_)) < 0) != mirrored) {
            break;
        }
    }
    return count;
}

/**
 * @brief Pack one placement in the ordinary raster transform convention.
 * @param draw Individual transformed placement with its final material tint.
 * @param shift Homogeneous clip translation for the current sample, or zero for Vulkan storage.
 * @return Byte layout consumed by all three mesh vertex stages.
 */
[[nodiscard]] inline RasterInstance PackRasterInstance(const Draw& draw, glm::vec2 shift) noexcept {
    const auto tint = draw.material_.color_;
    return {
        ShiftClip(draw.transform_, shift),
        draw.model_,
        RasterNormalMatrix(draw.model_),
        {tint.r_, tint.g_, tint.b_, 1}
    };
}

}  // namespace XOS::Nerion::Detail
#endif
