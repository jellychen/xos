/**
 * @file raycast-index.h
 * @brief Bounded, per-viewport acceleration for nearest surface queries.
 */
#ifndef NXR_SCENE_QUERY_RAYCAST_INDEX_H
#define NXR_SCENE_QUERY_RAYCAST_INDEX_H

#include "../geometry-bounds.h"

#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <unordered_map>
#include <vector>

namespace XOS::Nerion {
class Geometry;

/**
 * @brief Cache local triangle ranges across rays, instances and camera changes.
 * @details Queries may run concurrently between scene edits. Only weak geometry
 * identities are retained. Each window can drop its index independently.
 */
class RaycastIndex final {
public:

    /**
     * @brief Triangle count of one leaf in original draw order.
     */
    static constexpr std::uint32_t block_size_ = 64;

    /**
     * @brief Identify potentially intersecting blocks without reordering faces.
     * @param geometry Undeformed triangle source retained for this call.
     * @param first First active triangle, inclusive.
     * @param count Number of active triangles.
     * @param overlaps Synchronous local ray test for a conservative node bound.
     * @return Increasing block ids overlapping the ray and the active draw range.
     */
    [[nodiscard]] std::vector<std::uint32_t> Blocks(
        const std::shared_ptr<const Geometry>&            geometry,
        std::uint32_t                                     first,
        std::uint32_t                                     count,
        const std::function<bool(const GeometryBounds&)>& overlaps);

private:

    struct Tree;
    /**
     * @brief Guard revision lookup and eviction only. Independent builds run outside the lock.
     */
    std::mutex                                                 mutex_;
    std::unordered_map<const Geometry*, std::shared_ptr<Tree>> trees_;
    /**
     * @brief Track the retained node budget and the last-use clock for eviction.
     */
    std::size_t   nodes_{};
    std::uint64_t clock_{};
};
}
#endif
