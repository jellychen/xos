/**
 * @file morph-deltas.cc
 * @brief Packs immutable vertex displacement streams and sparse per-frame influences.
 */

#include "morph-deltas.h"

#include <algorithm>
#include <array>
#include <bit>
#include <limits>
#include <stdexcept>

namespace XOS::Nerion::Detail {
namespace {

/**
 * @brief Shader sentinel meaning that a target has no deltas for this attribute.
 */
constexpr auto absent = std::numeric_limits<std::uint32_t>::max();

/**
 * @brief Visit existing attribute arrays in their exact packed order.
 * @param target Render target receiving the pass output.
 * @return Views of the source morph streams in shader attribute order.
 */
auto Attributes(const MorphTarget& target) {
    return std::array{
        std::span{target.positions_}, std::span{target.normals_}, std::span{target.tangents_}};
}

}  // namespace

/**
 * @brief Return the number of RGBA32F elements needed by the supplied attribute streams.
 * @param geometry Geometry containing the vertices and attribute streams needed by the operation.
 * @return Number of RGBA32F elements required by the packed streams.
 */
std::size_t MorphTexelCount(const Geometry& geometry) {
    std::size_t count = 0;
    for (const auto& target : geometry.MorphTargets()) {
        for (const auto size :
             {target.positions_.size(),
              target.normals_.size(),
              target.tangents_.size(),
              target.colors_.size()}) {
            if (size >= absent - count) {
                throw std::length_error("Morph displacement offsets exceed the GPU layout range");
            }
            count += size;
        }
    }
    return count;
}

/**
 * @brief Pack existing attribute streams once in position, normal, tangent order per target.
 * @param geometry Geometry containing the vertices and attribute streams needed by the operation.
 * @param destination Caller-provided storage receiving the result.
 */
void PackMorphDeltas(const Geometry& geometry, std::span<glm::vec4> destination) {
    auto output = destination.begin();
    for (const auto& target : geometry.MorphTargets()) {
        for (const auto stream : Attributes(target)) {
            output = std::ranges::transform(stream, output, [](Vec3 delta) {
                         return glm::vec4{delta.x_, delta.y_, delta.z_, 0};
                     }).out;
        }
        output = std::ranges::transform(target.colors_, output, [](Color delta) {
                     return glm::vec4{delta.r_, delta.g_, delta.b_, delta.a_};
                 }).out;
    }
}

/**
 * @brief Snapshot active targets as three attribute offsets and the bit pattern of their weight.
 * @details Point shaders use the mesh normal lane for their RGBA delta stream.
 * @param geometry Geometry containing the vertices and attribute streams needed by the operation.
 * @param weights Morph target influences used by the operation.
 * @return Packed offsets and bit-encoded weights for the active morph targets.
 */
std::vector<glm::uvec4> ActiveMorphs(const Geometry& geometry, const MorphWeights& weights) {
    const auto              values  = weights.ResolvedValues();
    const auto              targets = geometry.MorphTargets();
    std::vector<glm::uvec4> active;
    std::uint32_t           offset = 0;
    for (std::size_t i = 0; i < targets.size(); ++i) {
        glm::uvec4  entry{absent, absent, absent, std::bit_cast<std::uint32_t>(values[i])};
        const auto& target = targets[i];
        // Geometry validates that mesh normals and point colors are mutually exclusive.
        const auto addStream = [&](unsigned attribute, std::size_t size) {
            if (size) {
                if (size >= absent - offset) {
                    throw std::length_error(
                        "Morph displacement offsets exceed the GPU layout range");
                }
                entry[attribute] = offset;
                offset += static_cast<std::uint32_t>(size);
            }
        };
        const auto streams = Attributes(target);
        for (unsigned attribute = 0; attribute < streams.size(); ++attribute) {
            addStream(attribute, streams[attribute].size());
        }
        addStream(1, target.colors_.size());
        if (values[i] != 0 && (entry.x != absent || entry.y != absent || entry.z != absent)) {
            active.push_back(entry);
        }
    }
    return active;
}

}  // namespace XOS::Nerion::Detail
