/**
 * @file world-occluder-partitions.h
 * @brief Cache spatially ordered, exact triangle partitions of published draw ranges.
 */

#ifndef NXR_POSTPROCESS_WORLD_OCCLUDER_PARTITIONS_H
#define NXR_POSTPROCESS_WORLD_OCCLUDER_PARTITIONS_H

#include "../../adapter/draw.h"

#include <cstdint>
#include <memory>
#include <span>
#include <utility>
#include <vector>

namespace XOS::Nerion::Detail {

/**
 * @brief Reuse dense triangle ordering across animation and world transforms.
 * @details Owned by one compositor. Cache entries borrow the immutable geometry lifetime and
 * are bounded independently of the number of meshes or views using the geometry.
 */
class WorldOccluderPartitions final {
public:

    /**
     * @brief Borrow the unique source vertices and the triangle corner remap into that span.
     */
    using Partition = std::pair<std::span<const std::uint32_t>, std::span<const std::uint32_t>>;

    /**
     * @brief Locate a spatial partition for the exact, complete published triangle range.
     * @param draw Recorded triangle mesh whose geometry owns immutable attribute buffers.
     * @return Vertex and corner spans valid until the next Access call.
     */
    [[nodiscard]] Partition Access(const Draw& draw);

private:

    /**
     * @brief Cached triangle order and vertex remap for one version and draw range.
     */
    struct Entry {
        /**
         * @brief Weak reference to the immutable published geometry used to build this entry.
         */
        std::weak_ptr<const Geometry> geometry_;

        /**
         * @brief First element and count of the recorded draw, including material groups.
         */
        DrawRange range_;

        /**
         * @brief Unique source vertex indices in first-use order.
         */
        std::vector<std::uint32_t> vertices_;

        /**
         * @brief Spatially ordered triangle corners indexing the compact vertex list.
         */
        std::vector<std::uint32_t> corners_;
    };

    /**
     * @brief Fixed-size LRU in recency order, with the newest entry at the back.
     */
    std::vector<Entry> entries_;
};

}  // namespace XOS::Nerion::Detail
#endif
