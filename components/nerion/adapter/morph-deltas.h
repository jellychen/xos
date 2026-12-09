/**
 * @file morph-deltas.h
 * @brief Packed morph displacement layout shared by native vertex stages.
 */

#ifndef NXR_ADAPTER_MORPH_DELTAS_H
#define NXR_ADAPTER_MORPH_DELTAS_H

#include "../scene/geometry.h"
#include "../scene/morph-weights.h"
#include "morph-influences.h"

#include <glm/vec4.hpp>

namespace XOS::Nerion::Detail {

/**
 * @brief Largest influence count, including the optional tinted base RGB record.
 */
inline constexpr auto morphRecordCapacity = 2 * MorphWeights::capacity_ + 1;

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
    XOS::Common::SmallVector<glm::uvec4, 4> streams_;

    /**
     * @brief Points carry RGBA in the normal lane and have no separate color records.
     */
    bool points_{};
};

/**
 * @brief Check for an active mesh RGBA morph in a packed snapshot.
 * @param records Active geometry deltas in backend layout.
 */
[[nodiscard]] bool HasMorphColor(std::span<const glm::uvec4> records) noexcept;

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
 * @brief Return the number of RGBA32F elements needed by the supplied attribute streams.
 */
[[nodiscard]] std::size_t MorphTexelCount(const Geometry& geometry);

/**
 * @brief Pack position, normal, tangent and color streams in target order.
 */
void PackMorphDeltas(const Geometry& geometry, std::span<glm::vec4> destination);

/**
 * @brief Precompute a shared mesh pose using the same offsets as the GPU vertex stage.
 * @param geometry Triangle mesh with its immutable base and canonical relative targets.
 * @param records Complete active pose, including any base color multiplier.
 * @return Geometry with the same vertex order, or null when GPU arithmetic must be retained.
 */
[[nodiscard]] std::shared_ptr<const Geometry> BakeMeshMorph(
    const Geometry& geometry, std::span<const glm::uvec4> records);

/**
 * @brief Snapshot nonzero targets and their vertex attribute offsets for the backend shaders.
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
