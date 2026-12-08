/**
 * @file raster-instance.h
 * @brief Common input data and eligibility rules for native mesh instancing.
 */

#ifndef NXR_ADAPTER_RASTER_INSTANCE_H
#define NXR_ADAPTER_RASTER_INSTANCE_H

#include "clip-shift.h"
#include "draw.h"
#include "raster-instance-upload.h"

#include <glm/gtc/matrix_inverse.hpp>

#include <algorithm>
#include <array>
#include <bit>
#include <cstddef>
#include <cstring>
#include <limits>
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
     * @brief Inverse-transpose surface basis, morph offset and count in column 3.x/y,
     * and the orientation sign in column 3.w. Morph metadata is bit-cast from unsigned values.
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
    // per-draw matrix in the fragment stage. Skinning uses the individual joint stream.
    if (!draw.instance_group_ || draw.Material().Transparent() || draw.Material().Transmissive() ||
        draw.Material().Shadow() || draw.Material().SpriteSettings() || !draw.Material().DepthWrite() ||
        !draw.Palette().empty() || draw.reflection_ || draw.world_emitter_) {
        return false;
    }
    const auto* surface = draw.Material().Surface();
    return !surface || !surface->normal_map_ ||
           surface->normal_map_space_ != NormalMapSpace::OBJECT;
}

/**
 * @brief Count consecutive compatible placements in the current render range.
 * @param draws Contiguous suffix of this draw phase, beginning with the candidate.
 * @param limit Maximum number of records available for one native command.
 * @param morphLimit Maximum number of influences in a batch's local morph block.
 * @return Number of positions the backend can submit together, always at least one.
 */
[[nodiscard]] inline std::size_t RasterInstanceCount(
    std::span<const Draw> draws,
    std::size_t           limit,
    std::size_t           morphLimit = std::numeric_limits<std::size_t>::max()) noexcept {
    if (draws.size() < 2 || !CanBatchRasterInstance(draws.front())) {
        return 1;
    }
    const auto& first    = draws.front();
    const bool  mirrored = glm::determinant(glm::mat3(first.model_)) < 0;
    const auto  bias     = first.DepthBias();
    auto        morphCount = first.Morph().size();
    if (morphCount > morphLimit) {
        return 1;
    }
    // A winding change requires a new raster command even for a double-sided lit material.
    const auto  end   = std::min(draws.size(), limit);
    std::size_t count = 1;
    for (; count < end; ++count) {
        const auto& candidate = draws[count];
        if (candidate.instance_group_ != first.instance_group_ ||
            candidate.geometry_ != first.geometry_ || !candidate.Palette().empty() ||
            candidate.reflection_ || candidate.world_emitter_ ||
            candidate.range_ != first.range_ ||
            (glm::determinant(glm::mat3(candidate.model_)) < 0) != mirrored) {
            break;
        }
        // A shared immutable snapshot has already passed the first record's material checks.
        if (!candidate.material_.Shares(first.material_) &&
            (!CanBatchRasterInstance(candidate) ||
             candidate.Material().depth_func_ != first.Material().depth_func_ ||
             candidate.Material().color_write_ != first.Material().color_write_ ||
             candidate.DepthBias() != bias)) {
            break;
        }
        // Consecutive placements borrowing one snapshot can use the same influence records.
        if (candidate.pose_ != draws[count - 1].pose_) {
            const auto size = candidate.Morph().size();
            if (size > morphLimit - morphCount) {
                break;
            }
            morphCount += size;
        }
    }
    return count;
}

/**
 * @brief Refresh one placement if a retained GPU record no longer describes it.
 * @param draw Individual transformed placement with its final material tint.
 * @param shift Homogeneous clip translation for the current sample, or zero for Vulkan storage.
 * @param morphFirst First active influence in the backend's bound storage block.
 * @param destination Aligned or byte-addressable destination for a complete placement record.
 * @param initialized Whether the destination already contains a complete native record.
 * @return True if any instance storage was written.
 */
[[nodiscard]] inline bool StoreRasterInstance(
    const Draw& draw, glm::vec2 shift, std::uint32_t morphFirst,
    std::byte* destination, bool initialized) noexcept {
    const auto&    rgb = draw.MaterialColor();
    const glm::vec4 tint{rgb.r_, rgb.g_, rgb.b_, 1};
    const auto     transform = ShiftClip(draw.transform_, shift);
    const auto     count     = static_cast<std::uint32_t>(draw.Morph().size());
    const std::array offsets{morphFirst, count};
    // Compare the exact source values. The derived normal matrix is a function of model alone.
    // Influence coefficients may change even when their offset and count in this record stay valid.
    if (initialized &&
        std::memcmp(destination + offsetof(RasterInstance, transform_), &transform,
                    sizeof(transform)) == 0 &&
        std::memcmp(destination + offsetof(RasterInstance, model_), &draw.model_,
                    sizeof(draw.model_)) == 0 &&
        std::memcmp(destination + offsetof(RasterInstance, normal_) + 3 * sizeof(glm::vec4),
                    offsets.data(), sizeof(offsets)) == 0 &&
        std::memcmp(destination + offsetof(RasterInstance, tint_), &tint, sizeof(tint)) == 0) {
        return false;
    }
    auto normal = RasterNormalMatrix(draw.model_);
    normal[3].x = std::bit_cast<float>(morphFirst);
    normal[3].y = std::bit_cast<float>(count);
    const RasterInstance record{transform, draw.model_, normal, tint};
    std::memcpy(destination, &record, sizeof(record));
    return true;
}

/**
 * @brief Pack a batch alongside its active morph records for native GLES and Metal buffers.
 * @param draws Accepted, consecutive placements of one geometry.
 * @param shift Clip shift for the active subpixel sample.
 * @param records Writable instance bytes, including raw mapped GPU buffers.
 * @param morph Output storage covering the accepted batch's influence budget.
 * @param initialized Number of complete records already stored at the start of records.
 * @return Number of populated influences and records changed in the placement stream.
 */
[[nodiscard]] inline RasterInstanceUpload PackRasterInstanceBatch(
    std::span<const Draw> draws, glm::vec2 shift, std::span<std::byte> records,
    std::span<glm::uvec4> morph, std::size_t initialized = 0) noexcept {
    RasterInstanceUpload upload;
    std::uint32_t first = 0;
    const DrawPose* previous = nullptr;
    for (std::size_t index = 0; index < draws.size(); ++index) {
        const auto& draw = draws[index];
        if (draw.pose_.get() != previous) {
            const auto values = draw.Morph();
            first = static_cast<std::uint32_t>(upload.influences_);
            std::ranges::copy(values, morph.begin() + upload.influences_);
            upload.influences_ += values.size();
            previous = draw.pose_.get();
        }
        upload.modified_ += StoreRasterInstance(draw, shift, first,
            records.data() + index * sizeof(RasterInstance), index < initialized);
    }
    return upload;
}

}  // namespace XOS::Nerion::Detail
#endif
