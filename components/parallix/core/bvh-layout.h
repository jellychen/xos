/**
 * @file bvh-layout.h
 * @brief Define the shared word layout for host refits and device traversal.
 */

#ifndef PARALLIX_CORE_BVH_LAYOUT_H
#define PARALLIX_CORE_BVH_LAYOUT_H

#include <cstdint>

namespace XOS::Parallix::Detail {

/**
 * @brief Internal binding shared by device assembly and traversal.
 */
inline constexpr auto kScene = "parallix.bvh.nodes";

/**
 * @brief Header stores the node count and the number of embedded triangles.
 */
inline constexpr std::uint32_t kHeaderWords = 2;

/**
 * @brief Flag a sparse group directory between the nodes and the face payload.
 * The upper bit is free because every node occupies eight addressable words.
 */
inline constexpr std::uint32_t kGroupedBvh = 0x80000000u;

/**
 * @brief Impossible ungrouped node count. Traversal and attribute lookup reject this header.
 */
inline constexpr std::uint32_t kInvalidTopology = kGroupedBvh - 1;

/**
 * @brief Each node stores two corners, its subtree end and a one-based primitive ID.
 */
inline constexpr std::uint32_t kNodeWords = 8;

/**
 * @brief Three packed xyz vertices for each face.
 */
inline constexpr std::uint32_t kFaceWords = 9;

/**
 * @brief Indexed faces store contiguous triangle positions followed by three point IDs per face.
 * The next word gives the original point count, followed by positions and optional velocities.
 */
inline constexpr std::uint32_t kIndexedFaceWords = kFaceWords + 3;

/**
 * @brief Count the trailing point array words, including the count itself.
 * @param points Number of original points, including unused vertices.
 * @param velocities Include one velocity per point.
 * @return Wide byte-independent size for checked packing.
 */
[[nodiscard]] constexpr std::uint64_t VertexWords(std::uint32_t points, bool velocities) noexcept {
    return 1ull + std::uint64_t(points) * (velocities ? 6u : 3u);
}

}  // namespace XOS::Parallix::Detail

#endif
