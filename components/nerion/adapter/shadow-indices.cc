/**
 * @file shadow-indices.cc
 * @brief Improve vertex reuse in opaque shadow draws without modifying authored buffers.
 */

#include "shadow-indices.h"

#include "draw.h"

#include <algorithm>
#include <array>
#include <bit>
#include <limits>
#include <new>
#include <numeric>
#include <span>
#include <type_traits>
#include <unordered_map>

namespace XOS::Nerion::Detail {
namespace {

/**
 * @brief Ignore small triangle streams that rarely recover a separate index allocation.
 */
constexpr std::size_t kMinimumIndices = 3 * 64;

/**
 * @brief Compare the exact input components, including the sign of zero.
 * @param a Left source position or delta.
 * @param b Right source position or delta.
 * @return True when GPU position arithmetic sees identical source bits.
 */
[[nodiscard]] bool SamePosition(const Vec3& a, const Vec3& b) noexcept {
    return std::bit_cast<std::uint32_t>(a.x_) == std::bit_cast<std::uint32_t>(b.x_) &&
           std::bit_cast<std::uint32_t>(a.y_) == std::bit_cast<std::uint32_t>(b.y_) &&
           std::bit_cast<std::uint32_t>(a.z_) == std::bit_cast<std::uint32_t>(b.z_);
}

/**
 * @brief Compute an opaque depth vertex's representative source index.
 * @param geometry Mesh containing the base positions and every possible positional Morph stream.
 * @return One canonical original vertex index per authored vertex.
 */
[[nodiscard]] std::vector<std::uint32_t> WeldShadowVertices(const Geometry& geometry) {
    const auto vertices = geometry.Vertices();
    // Only position streams are read by the opaque shadow instance shader.
    std::vector<std::span<const Vec3>> deltas;
    for (const auto& target : geometry.MorphTargets()) {
        if (!target.positions_.empty()) {
            deltas.emplace_back(target.positions_);
        }
    }

    std::unordered_multimap<std::uint64_t, std::uint32_t> representatives;
    representatives.reserve(vertices.size());
    std::vector<std::uint32_t> remap(vertices.size());
    for (std::uint32_t index = 0; index < vertices.size(); ++index) {
        // Include the base and every positional target so the topology is valid for every pose.
        constexpr std::uint64_t kOffset = 14695981039346656037ull;
        constexpr std::uint64_t kPrime  = 1099511628211ull;
        auto                    hash    = kOffset;
        const auto              mix     = [&](const Vec3& v) {
            for (const float component : {v.x_, v.y_, v.z_}) {
                hash = (hash ^ std::bit_cast<std::uint32_t>(component)) * kPrime;
            }
        };
        mix(vertices[index].position_);
        for (const auto stream : deltas) {
            mix(stream[index]);
        }

        const auto [first, last] = representatives.equal_range(hash);
        const auto match         = std::find_if(first, last, [&](const auto& entry) {
            const auto candidate = entry.second;
            return SamePosition(vertices[index].position_, vertices[candidate].position_) &&
                   std::ranges::all_of(deltas, [&](const auto stream) {
                       return SamePosition(stream[index], stream[candidate]);
                   });
        });
        if (match == last) {
            representatives.emplace(hash, index);
            remap[index] = index;
        } else {
            remap[index] = match->second;
        }
    }
    return remap;
}

/**
 * @brief Emit welded triangles by walking their shared, recently transformed vertices.
 * @param indices Original indexed triangles in authored order.
 * @param remap Canonical original vertex index for each authored vertex.
 * @return Reordered triangles with original winding and identical depth inputs.
 */
[[nodiscard]] std::vector<std::uint32_t> OrderShadowTriangles(
    std::span<const std::uint32_t> indices,
    std::span<const std::uint32_t> remap) {
    const auto triangleCount = indices.size() / 3;
    // Use a contiguous list of incident faces per vertex, including repeated corners of
    // degenerate faces. Prefix sums locate each vertex's interval in one allocation.
    std::vector<std::size_t> starts(remap.size() + 1);
    for (const auto index : indices) {
        ++starts[std::size_t{remap[index]} + 1];
    }
    std::partial_sum(starts.begin(), starts.end(), starts.begin());

    auto                     pending = starts;
    std::vector<std::size_t> adjacent(indices.size());
    for (std::size_t i = 0; i < indices.size(); ++i) {
        adjacent[pending[remap[indices[i]]]++] = i / 3;
    }
    // The insertion cursors are no longer needed. Reuse them for live corner counts.
    for (std::size_t v = 0; v < remap.size(); ++v) {
        pending[v] = starts[v + 1] - starts[v];
    }

    constexpr std::size_t                    kCacheEntries = 16;
    constexpr auto                           kNoVertex = std::numeric_limits<std::uint32_t>::max();
    std::array<std::uint32_t, kCacheEntries> cache;
    cache.fill(kNoVertex);
    std::size_t                cursor = 0;
    std::vector<unsigned char> emitted(triangleCount);
    std::vector<std::uint32_t> ordered;
    ordered.reserve(indices.size());

    // If the cache has no incident work, resume at the first unvisited authored face.
    for (std::size_t seed = 0; seed < triangleCount; ++seed) {
        if (emitted[seed]) {
            continue;
        }
        auto vertex = remap[indices[3 * seed]];
        while (vertex != kNoVertex) {
            for (auto pos = starts[vertex]; pos < starts[std::size_t{vertex} + 1]; ++pos) {
                const auto face = adjacent[pos];
                if (emitted[face]) {
                    continue;
                }
                emitted[face] = 1;
                // Keep all three corners in source order to retain winding and edge rules.
                for (const auto index : indices.subspan(face * 3, 3)) {
                    const auto point = remap[index];
                    ordered.push_back(point);
                    --pending[point];
                    if (std::ranges::find(cache, point) == cache.end()) {
                        cache[cursor++ % cache.size()] = point;
                    }
                }
            }

            // Finish smaller fans first to keep fewer vertices live. Prefer the most
            // recent cache entry when two candidates have the same number of corners.
            vertex        = kNoVertex;
            auto smallest = std::numeric_limits<std::size_t>::max();
            for (std::size_t age = 1; age <= std::min(cursor, cache.size()); ++age) {
                const auto point = cache[(cursor - age) % cache.size()];
                const auto count = pending[point];
                if (count && count < smallest) {
                    vertex   = point;
                    smallest = count;
                }
            }
        }
    }
    return ordered;
}

/**
 * @brief Count vertex reuse in a small fixed-size FIFO cache.
 * @tparam Width Cache entries used to estimate reuse across native vertex processors.
 * @param indices Triangle stream, in the order it will be submitted.
 * @return Number of modeled post-transform vertex cache misses.
 */
template <std::size_t Width>
[[nodiscard]] std::size_t CountCacheMisses(std::span<const std::uint32_t> indices) noexcept {
    std::array<std::uint32_t, Width> cache;
    cache.fill(std::numeric_limits<std::uint32_t>::max());
    std::size_t misses = 0;
    for (const auto index : indices) {
        // Reuse hits leave the FIFO unchanged. Only new work replaces the oldest entry.
        if (std::ranges::find(cache, index) == cache.end()) {
            cache[misses++ % Width] = index;
        }
    }
    return misses;
}

}  // namespace

/**
 * @brief Match an opaque instance batch to the complete range covered by its alternate stream.
 * @param draw Caster packet already accepted by the position-only depth path.
 * @return True when its triangle order can change without altering the selected primitives.
 */
bool CanUseShadowIndices(const Draw& draw) noexcept {
    const auto indices = draw.geometry_->Indices();
    const auto range   = draw.NativeRange();
    return indices.size() >= kMinimumIndices && !range.first_ && range.count_ == indices.size();
}

/**
 * @brief Build a position-equivalent triangle stream favorable to a small GPU vertex cache.
 * @param geometry Source of original triangles, base vertex positions, and Morph targets.
 * @return Owned alternate indices, or empty for an unsuitable mesh or unavailable scratch.
 */
std::vector<std::uint32_t> MakeShadowIndices(const Geometry& geometry) {
    const auto& bounds  = geometry.LocalBounds();
    const auto  indices = geometry.Indices();
    const auto  vertex  = geometry.Vertices();
    if (geometry.Topology() != PrimitiveTopology::TRIANGLES || !bounds ||
        indices.size() < kMinimumIndices ||
        vertex.size() > std::numeric_limits<std::uint32_t>::max()) {
        return {};
    }

    try {
        const auto remap     = WeldShadowVertices(geometry);
        auto       optimized = OrderShadowTriangles(indices, remap);

        // Skip the extra GPU buffer for an already well-ordered mesh or marginal estimates.
        const auto worthUploading = [&](auto width) {
            const auto original = CountCacheMisses<decltype(width)::value>(indices);
            const auto revised  = CountCacheMisses<decltype(width)::value>(optimized);
            return revised < original - original / 10;
        };
        if (worthUploading(std::integral_constant<std::size_t, 16>{}) &&
            worthUploading(std::integral_constant<std::size_t, 32>{})) {
            return optimized;
        }
    } catch (const std::bad_alloc&) {
        // Rasterization can still use the authored element stream under memory pressure.
    }
    return {};
}

}  // namespace XOS::Nerion::Detail
