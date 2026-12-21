/**
 * @file morph-deltas.h
 * @brief Morph displacements shared by scene capture and native vertex stages.
 */

#ifndef NXR_RENDER_SCENE_MORPH_DELTAS_H
#define NXR_RENDER_SCENE_MORPH_DELTAS_H

#include "geometry.h"
#include "morph-weights.h"
#include "morph-influences.h"

#include <glm/vec4.hpp>

#include <span>
#include <utility>

namespace XOS::Nerion::Detail {

/**
 * @brief Largest influence count, including the optional tinted base RGB record.
 */
inline constexpr auto morphRecordCapacity = 2 * MorphWeights::capacity_ + 1;

/**
 * @brief Active CPU position streams with the weights actually submitted to the GPU.
 * @details The geometry owns the borrowed arrays. Sparse poses typically fit inline.
 */
using PositionMorphs = MorphBuffer<std::pair<std::span<const Vec3>, float>, 2>;

/**
 * @brief Resolve immutable attribute offsets once for each mesh collection.
 * @details Use one layout to pack the inherited pose and every independent instance pose.
 * The layout owns the offsets and never retains mutable scene state.
 */
class MorphLayout final {
public:

    /**
     * @brief Compute the packed stream addresses for the geometry's targets.
     * @param geometry Geometry contributing fixed attribute streams in target order.
     * @throws std::length_error When the packed vertex streams exceed the native address range.
     */
    explicit MorphLayout(const Geometry& geometry);

    /**
     * @brief Capture nonzero coefficients in shader order.
     * @param values One resolved coefficient for each target in this layout.
     * @return Owned sparse influences with native attribute offsets and weight bits.
     */
    [[nodiscard]] MorphInfluences Capture(std::span<const float> values) const;

private:

    /**
     * @brief Position, normal, tangent and RGBA offsets for each target.
     */
    MorphBuffer<glm::uvec4, 4> streams_;

    /**
     * @brief Points carry RGBA in the normal lane and have no separate color records.
     */
    bool points_{};
};

/**
 * @brief Check for an active mesh RGBA morph in a packed snapshot.
 * @param records Active geometry deltas in backend layout.
 * @return Whether at least one record modifies a vertex color.
 */
[[nodiscard]] bool HasMorphColor(std::span<const glm::uvec4> records) noexcept;

/**
 * @brief Decode the position components of an immutable native morph pose.
 * @param geometry Owner of the canonical delta streams and their native offsets.
 * @param records Captured pose in accumulation order, including optional RGB records.
 * @return Borrowed position arrays and resolved weights, in shader order.
 */
[[nodiscard]] PositionMorphs DecodePositionMorphs(
    const Geometry&             geometry,
    std::span<const glm::uvec4> records);

/**
 * @brief Prefix an instance's base RGB multiplier before applying vertex color deltas.
 * @param records Active mesh morphs with at least one color record.
 * @param geometry Source geometry retaining the authored absolute color mask.
 * @param weights Resolved coefficients in the geometry's target order.
 * @param tint Instance RGB before blending the target colors.
 */
void PrependMorphColorTint(
    MorphInfluences&       records,
    const Geometry&        geometry,
    std::span<const float> weights,
    Vec3                   tint);

/**
 * @brief Measure the space required by the packed attribute streams.
 * @param geometry Geometry owning the immutable morph targets.
 * @return Number of RGBA32F elements required by PackMorphDeltas().
 * @throws std::length_error If an offset would overlap a reserved record tag.
 */
[[nodiscard]] std::size_t MorphTexelCount(const Geometry& geometry);

/**
 * @brief Pack position, normal, tangent and color streams in target order.
 * @param geometry Geometry owning the source attributes.
 * @param destination Writable span of at least MorphTexelCount(geometry) elements.
 */
void PackMorphDeltas(const Geometry& geometry, std::span<glm::vec4> destination);

/**
 * @brief Precompute a shared mesh pose using the same offsets as the GPU vertex stage.
 * @param geometry Triangle mesh with its immutable base and canonical relative targets.
 * @param records Complete active pose, including any base color multiplier.
 * @param preserveSkin Retain skin influences for callers that evaluate the joint palette
 * separately.
 * @return Geometry with the same vertex order, or null when GPU arithmetic must be retained.
 */
[[nodiscard]] std::shared_ptr<const Geometry> BakeMeshMorph(
    const Geometry&             geometry,
    std::span<const glm::uvec4> records,
    bool                        preserveSkin = false);

/**
 * @brief Snapshot nonzero targets and their vertex attribute offsets.
 * @param geometry Geometry owning the animated target streams.
 * @param values Resolved weights in target order.
 * @return Owned sparse records in the order used by CPU and GPU deformation.
 * @throws std::length_error If an offset would overlap a reserved record tag.
 */
[[nodiscard]] MorphInfluences ActiveMorphs(const Geometry& geometry, std::span<const float> values);

/**
 * @brief Pack a weight object's resolved coefficients after interpolating its key shapes.
 * @param geometry Geometry owning the animated target streams.
 * @param weights Node or instance weight object.
 * @return Only the active backend influence records.
 */
[[nodiscard]] inline MorphInfluences ActiveMorphs(
    const Geometry&     geometry,
    const MorphWeights& weights) {
    return ActiveMorphs(geometry, weights.ResolvedValues());
}

}  // namespace XOS::Nerion::Detail
#endif
