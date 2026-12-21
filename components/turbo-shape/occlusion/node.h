/**
 * @file node.h
 * @brief Contiguous child bounds for four-way slab testing.
 */

#ifndef TS_OCCLUSION_NODE_H
#define TS_OCCLUSION_NODE_H

#include <atomic>
#include <cstdint>

namespace XOS::TS::Detail {

/**
 * @brief Each aligned record describes up to four consecutive subtrees or triangle runs.
 * @details The builder writes all four lanes, including padding for the last partial group.
 */
struct alignas(128) OcclusionNode {
    /**
     * @brief Lower slab coordinates in model units, indexed by axis and child lane.
     */
    float low_[3][4];

    /**
     * @brief Upper slab coordinates in model units, with the same lane order as low_.
     */
    float high_[3][4];

    /**
     * @brief First child or leaf face. A pending lazy node holds its first face here.
     */
    std::uint32_t first_;

    /**
     * @brief Low four bits identify live children, excluding any duplicate padding boxes.
     */
    std::uint8_t mask_;

    /**
     * @brief True when a lane addresses a triangle run instead of a child node.
     */
    bool leaves_;

    /**
     * @brief Number of four-way levels below an unexpanded node, zero for a bottom node.
     */
    std::uint8_t height_;

    /**
     * @brief Atomic publication byte for lazy nodes, accessed through atomic_ref after setup.
     */
    std::uint8_t state_;

    /**
     * @brief Immutable XYZ minima for a coarse face range, independent of this node's lanes.
     */
    float range_low_[3];

    /**
     * @brief Immutable XYZ maxima paired with range_low_ in the reserved padding.
     */
    float range_high_[3];
};

static_assert(sizeof(OcclusionNode) == 128);

/**
 * @brief A parent has assigned this range but traversal has not entered it.
 */
inline constexpr std::uint8_t kPendingNode = 0;

/**
 * @brief A single reader is computing this node's four child intervals.
 */
inline constexpr std::uint8_t kBuildingNode = 1;

/**
 * @brief Child boxes and all valid child descriptors have been published.
 */
inline constexpr std::uint8_t kReadyNode = 2;

/**
 * @brief At least one reader must be notified after the current expansion completes.
 */
inline constexpr std::uint8_t kWaitingNode = 3;

}

#endif
