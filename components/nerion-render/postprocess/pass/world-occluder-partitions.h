/**
 * @file world-occluder-partitions.h
 * @brief Cache spatially ordered, exact triangle partitions of published draw ranges.
 */

#ifndef NXR_RENDER_POSTPROCESS_WORLD_OCCLUDER_PARTITIONS_H
#define NXR_RENDER_POSTPROCESS_WORLD_OCCLUDER_PARTITIONS_H

#include "../../adapter/draw.h"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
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

    /**
     * @brief Append the last rigid placement of the partition selected by Access.
     * @param draw Same draw just passed to Access, without active deformation.
     * @param nodes Packed hierarchy whose branch offsets must match the cached placement.
     * @param triangles World corners whose triangle offsets must also match.
     * @return False without modifying either vector when any key differs.
     */
    [[nodiscard]] bool RestoreRigid(
        const Draw&             draw,
        std::vector<glm::vec4>& nodes,
        std::vector<glm::vec4>& triangles) const;

    /**
     * @brief Retain one rigid subtree in the selected LRU entry, never the complete scene.
     * @param draw Rigid draw passed to Access before building the subtree.
     * @param nodes Scene nodes including the new subtree at the end.
     * @param triangles Scene corners including the new geometry at the end.
     * @param nodeBase First vec4 of the new subtree.
     * @param cornerBase First vec4 of the new triangle range.
     */
    void RememberRigid(
        const Draw&                draw,
        std::span<const glm::vec4> nodes,
        std::span<const glm::vec4> triangles,
        std::size_t                nodeBase,
        std::size_t                cornerBase);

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

        /**
         * @brief Exact model matrix of a completed rigid subtree. Empty during replacement.
         */
        std::optional<Matrix> placement_;

        /**
         * @brief Prior node and corner offsets in vec4 units for absolute traversal indices.
         */
        std::size_t node_base_{};
        std::size_t corner_base_{};

        /**
         * @brief Preorder visibility records and transformed vertices for this range only.
         */
        std::vector<glm::vec4> nodes_;
        std::vector<glm::vec4> triangles_;
    };

    /**
     * @brief Fixed-size LRU in recency order, with the newest entry at the back.
     */
    std::vector<Entry> entries_;
};

}  // namespace XOS::Nerion::Detail
#endif
