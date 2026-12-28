/**
 * @file bvh-refit.h
 * @brief Share compact device tree addressing and lazy update kernels.
 */

#ifndef PARALLIX_CORE_BVH_REFIT_H
#define PARALLIX_CORE_BVH_REFIT_H

#include "ir/kernel.h"

#include <bit>
#include <optional>

namespace XOS::Parallix::Detail {

/**
 * @brief Retain layout metadata independently of borrowed construction inputs.
 * Lazily recorded programs are protected by the owning computer's queue lock.
 */
struct BvhRefit {
    /**
     * @brief Leaf count in the original build.
     */
    std::uint32_t count_;

    /**
     * @brief Number of indexed vertices including unreferenced points.
     */
    std::uint32_t points_;

    /**
     * @brief Packed words per primitive. Zero denotes plain bounds.
     */
    std::uint32_t stride_;

    /**
     * @brief Whether the indexed vertex block includes velocities.
     */
    bool velocities_;

    /**
     * @brief Lazy leaf update and internal bounds propagation programs.
     */
    std::optional<Kernel> update_, merge_;

    /**
     * @brief Record one leaf and attribute pass and an optional parent pass.
     * @param words Exact packed scene capacity in words.
     * @throws std::logic_error For invalid recording operations.
     */
    void Prepare(std::uint32_t words);
};

/**
 * @brief Compute the preorder leaf index from a sorted rank.
 * @param rank Position in the original Morton order.
 * @param count Nonzero number of primitives.
 * @return Node index before conversion to a packed word address.
 */
[[nodiscard]] Value LeafIndex(Value rank, std::uint32_t count);

/**
 * @brief Merge completed children on one level of the compact tree.
 * @param tree Writable packed scene.
 * @param count Nonzero number of primitives.
 * @param refit Preserve escape links and primitive IDs on update.
 * @throws std::logic_error For an invalid recording.
 */
void MergeBounds(Value tree, std::uint32_t count, bool refit);

/**
 * @brief Visit occupied levels bottom-up without dispatching empty work.
 * @param count Primitive count.
 * @param emit Receives the parent count, width and depth at each level.
 */
inline void MergeLevels(std::uint32_t count, const auto& emit) {
    if (count < 2) {
        return;
    }
    const auto groups = std::bit_floor(count);
    const auto extra  = count - groups;
    for (auto width = 1u; width <= groups; width *= 2) {
        const auto n = width == 1 ? extra : groups / width;
        if (n) {
            emit(n, float(width), float(std::bit_width(groups / width) - 1));
        }
    }
}

}  // namespace XOS::Parallix::Detail

#endif
