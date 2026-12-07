/**
 * @file morph-deltas.h
 * @brief Packed morph displacement layout shared by native vertex stages.
 */

#ifndef NXR_ADAPTER_MORPH_DELTAS_H
#define NXR_ADAPTER_MORPH_DELTAS_H

#include "../scene/geometry.h"
#include "../scene/morph-weights.h"

#include <glm/vec4.hpp>

namespace XOS::Nerion::Detail {

/**
 * @brief Return the number of RGBA32F elements needed by the supplied attribute streams.
 */
[[nodiscard]] std::size_t MorphTexelCount(const Geometry& geometry);

/**
 * @brief Pack position, normal, tangent and point color streams in target order.
 */
void PackMorphDeltas(const Geometry& geometry, std::span<glm::vec4> destination);

/**
 * @brief Snapshot active targets as three attribute offsets and the bit pattern of their weight.
 */
[[nodiscard]] std::vector<glm::uvec4> ActiveMorphs(
    const Geometry&     geometry,
    const MorphWeights& weights);

}  // namespace XOS::Nerion::Detail
#endif
