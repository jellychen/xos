/**
 * @file instance-placement-cache.cc
 * @brief Match exact placement and visibility inputs before reusing recorded transforms.
 */

#include "instance-placement-cache.h"

#include <bit>
#include <cstring>

namespace XOS::Nerion::Detail {
namespace {

/**
 * @brief Encode all local bound coordinates used by the coarse and fine cullers.
 * @param bounds Finite local extent shared by the candidate placements.
 * @return Exact coordinate bits in minimum, maximum, center order.
 */
[[nodiscard]] std::array<std::uint32_t, 9> BoundBits(const GeometryBounds& bounds) noexcept {
    const auto& low    = bounds.minimum_;
    const auto& high   = bounds.maximum_;
    const auto& center = bounds.center_;
    return std::bit_cast<std::array<std::uint32_t, 9>>(std::array{
        low.x_, low.y_, low.z_, high.x_, high.y_, high.z_, center.x_, center.y_, center.z_});
}

}  // namespace

/**
 * @brief Recover the last compatible group without probing geometry buffers or repeating culling.
 * @param placements Original placement array and the current active prefix length.
 * @param world World matrix relative to the same camera traversal.
 * @param bounds Local geometry extent, which participates only when the frustum also exists.
 * @param frustum Camera culling volume, or null for full submission.
 * @return Source draw indices on an exact match, otherwise no range.
 */
std::optional<InstancePlacementCache::Range> InstancePlacementCache::Find(
    std::span<const MeshInstance> placements,
    const Matrix&                 world,
    const GeometryBounds*         bounds,
    const CameraFrustum*          frustum) const noexcept {
    const bool  culled = bounds && frustum;
    const auto& entry  = entries_[static_cast<std::size_t>(culled)];
    // Use bitwise world and bound equality to preserve the original floating-point decisions.
    if (!entry || entry->placements_.data() != placements.data() ||
        entry->placements_.size() != placements.size() ||
        std::memcmp(&entry->world_, &world, sizeof(Matrix)) != 0 ||
        (culled && (entry->frustum_ != frustum || entry->bounds_ != BoundBits(*bounds)))) {
        return std::nullopt;
    }
    return entry->draws_;
}

/**
 * @brief Save the full result for this visibility policy until a different group replaces it.
 * @param placements Stable authored placements used to produce the range.
 * @param world Owning matrix used during projection and culling.
 * @param bounds Inherited local extent, or null for unbounded geometry.
 * @param frustum Camera culling volume, or null when culling is disabled.
 * @param draws Complete source range within the unsorted draw list.
 */
void InstancePlacementCache::Remember(
    std::span<const MeshInstance> placements,
    const Matrix&                 world,
    const GeometryBounds*         bounds,
    const CameraFrustum*          frustum,
    Range                         draws) noexcept {
    const bool culled                          = bounds && frustum;
    entries_[static_cast<std::size_t>(culled)] = Entry{
        placements,
        world,
        culled ? frustum : nullptr,
        culled ? BoundBits(*bounds) : std::array<std::uint32_t, 9>{},
        draws};
}

}  // namespace XOS::Nerion::Detail
