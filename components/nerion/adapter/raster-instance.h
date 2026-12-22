/**
 * @file raster-instance.h
 * @brief Common input data and eligibility rules for native mesh instancing.
 */

#ifndef NXR_ADAPTER_RASTER_INSTANCE_H
#define NXR_ADAPTER_RASTER_INSTANCE_H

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
     * @brief Centered model-to-clip transform. The vertex shader applies the current sample shift.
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
 * @brief Extend one checked draw over its certified rigid continuation.
 * @param draw First packet of a recorded run or an ordinary individual placement.
 * @param available Number of packets remaining in the current backend pass or batch limit.
 * @return Count to advance, at least one even when no rigid range was recorded.
 */
[[nodiscard]] inline std::size_t RigidInstanceAdvance(
    const Draw& draw,
    std::size_t available) noexcept {
    return std::max(std::size_t{1}, std::min<std::size_t>(draw.rigid_instance_run_, available));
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
    const auto& first = draws.front();
#if defined(_WIN32)
    // On Windows a single large instanced command can run past the GPU watchdog
    // even when its transform buffer is small. Split before packing, so every
    // backend starts each chunk at instance zero with matching pose offsets.
    constexpr std::size_t elementBudget = 16u * 1024 * 1024;
    const auto elements = first.NativeRange(first.Wireframe()).count_;
    if (elements && limit > elementBudget / elements) {
        limit = std::max<std::size_t>(1, elementBudget / elements);
    }
#endif
    const auto  end   = std::min(draws.size(), limit);
    auto        count = RigidInstanceAdvance(first, end);
    if (count >= end) {
        return count;
    }
    const bool mirrored   = glm::determinant(glm::mat3(first.model_)) < 0;
    const auto bias       = first.DepthBias();
    auto       morphCount = first.Morph().size();
    if (morphCount > morphLimit) {
        return 1;
    }
    // A winding change requires a new raster command even for a double-sided lit material.
    while (count < end) {
        const auto& candidate = draws[count];
        if (candidate.instance_group_ != first.instance_group_ ||
            candidate.geometry_ != first.geometry_ || !candidate.Palette().empty() ||
            candidate.reflection_ || candidate.world_emitter_ || candidate.range_ != first.range_ ||
            (!SameMatrixBasis(candidate.model_, first.model_) &&
             (glm::determinant(glm::mat3(candidate.model_)) < 0) != mirrored)) {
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
        // A verified continuation has no pose and shares this candidate's entire raster state.
        count += RigidInstanceAdvance(candidate, end - count);
    }
    return count;
}

/**
 * @brief Refresh one placement if a retained GPU record no longer describes it.
 * @param draw Individual transformed placement with its final material tint.
 * @param morphFirst First active influence in the backend's bound storage block.
 * @param destination Aligned or byte-addressable destination for a complete placement record.
 * @param initialized Whether the destination already contains a complete native record.
 * @param attributeBytes Optional output for the number of bytes written outside the clip matrix.
 * @return Number of bytes written into the destination record.
 */
[[nodiscard]] inline std::size_t StoreRasterInstance(
    const Draw&   draw,
    std::uint32_t morphFirst,
    std::byte*    destination,
    bool          initialized,
    std::size_t*  attributeBytes = nullptr) noexcept {
    const auto&      rgb = draw.MaterialColor();
    const glm::vec4  tint{rgb.r_, rgb.g_, rgb.b_, 1};
    const auto       count = static_cast<std::uint32_t>(draw.Morph().size());
    const std::array offsets{morphFirst, count};
    const auto*      model = destination + offsetof(RasterInstance, model_);
    if (!initialized || std::memcmp(model, &draw.model_, kMatrixBasisBytes) != 0) {
        // Only an unwritten record or changed basis needs a new inverse transpose.
        auto normal = RasterNormalMatrix(draw.model_);
        normal[3].x = std::bit_cast<float>(morphFirst);
        normal[3].y = std::bit_cast<float>(count);
        const RasterInstance record{draw.transform_, draw.model_, normal, tint};
        std::memcpy(destination, &record, sizeof(record));
        if (attributeBytes) {
            *attributeBytes = sizeof(record) - sizeof(record.transform_);
        }
        return sizeof(record);
    }

    // A translated placement keeps its normal basis and winding. Patch its local origin
    // independently of the clip matrix, which can also change with the camera.
    const auto update =
        [&](std::size_t offset, const void* value, std::size_t size) -> std::size_t {
        auto* field = destination + offset;
        if (std::memcmp(field, value, size) == 0) {
            return 0;
        }
        std::memcpy(field, value, size);
        return size;
    };
    const auto transformBytes =
        update(offsetof(RasterInstance, transform_), &draw.transform_, sizeof(draw.transform_));
    const auto originBytes = update(
        offsetof(RasterInstance, model_) + kMatrixBasisBytes, &draw.model_[3], sizeof(glm::vec4));
    const auto morphBytes = update(
        offsetof(RasterInstance, normal_) + 3 * sizeof(glm::vec4), offsets.data(), sizeof(offsets));
    const auto tintBytes = update(offsetof(RasterInstance, tint_), &tint, sizeof(tint));
    if (attributeBytes) {
        *attributeBytes = originBytes + morphBytes + tintBytes;
    }
    return transformBytes + originBytes + morphBytes + tintBytes;
}

/**
 * @brief Pack a batch alongside its active morph records for native GLES and Metal buffers.
 * @param draws Accepted, consecutive placements of one geometry.
 * @param records Writable instance bytes, including raw mapped GPU buffers.
 * @param morph Output storage covering the accepted batch's influence budget.
 * @param initialized Number of complete records already stored at the start of records.
 * @return Populated influences and the interval and byte count written in the placement stream.
 */
[[nodiscard]] RasterInstanceUpload PackRasterInstanceBatch(
    std::span<const Draw> draws,
    std::span<std::byte>  records,
    std::span<glm::uvec4> morph,
    std::size_t           initialized = 0);

}  // namespace XOS::Nerion::Detail
#endif
