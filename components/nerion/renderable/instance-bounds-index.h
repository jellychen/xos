/**
 * @file instance-bounds-index.h
 * @brief Retained transform hierarchy in original instance order.
 */

#ifndef NXR_RENDERABLE_INSTANCE_BOUNDS_INDEX_H
#define NXR_RENDERABLE_INSTANCE_BOUNDS_INDEX_H

#include "instance-transform-bounds.h"
#include "mesh-instance.h"

#include <mutex>
#include <span>
#include <vector>

namespace XOS::Nerion::Detail {

/**
 * @brief Rebuild transform intervals lazily after edits, reusing them across Views.
 * @details Use only with one fixed-capacity array. Publish all edits before drawing it.
 */
class InstanceBoundsIndex final {
public:

    /**
     * @brief Upper limit on the number of slots examined individually in one leaf.
     */
    static constexpr std::size_t leaf_capacity_ = 128;

    /**
     * @brief Allocate the ordered tree for a placement source that exceeds one leaf.
     * @param count Fixed number of allocated slots, including inactive slots.
     */
    explicit InstanceBoundsIndex(std::size_t count);

    /**
     * @brief Invalidate ancestors after replacing a slot's affine matrix between frames.
     * @param index Index of the changed transform in the fixed array.
     */
    void Invalidate(std::size_t index) noexcept;

    /**
     * @brief Get the total span in slots represented by the root, including padding.
     * @return Root interval width. Children each cover half their parent's width.
     */
    [[nodiscard]] std::size_t Width() const noexcept {
        return leaves_ * leaf_capacity_;
    }

    /**
     * @brief Publish accurate intervals after edits and borrow them until the next edit.
     * @param instances Complete array, including slots outside an InstancedMesh's draw prefix.
     * @return Tree with root at index 1 and children at 2i and 2i+1.
     */
    [[nodiscard]] std::span<const InstanceTransformBounds> Resolve(
        std::span<const MeshInstance> instances) const;

private:

    /**
     * @brief Repair a dirty subtree, descending only into children with changed matrices.
     * @param index Node offset in the tree buffer.
     * @param first Beginning of the node's authored slot interval.
     * @param width Number of slots the node would cover without padding.
     * @param instances Complete fixed-capacity array remaining alive during resolution.
     */
    void Refresh(std::size_t index, std::size_t first, std::size_t width,
                 std::span<const MeshInstance> instances) const noexcept;

    /**
     * @brief Padded number of leaves, used to start invalidation at the edited slot's leaf.
     */
    std::size_t leaves_;

    /**
     * @brief Serialize first reads from concurrent Views after a scene edit.
     */
    mutable std::mutex mutex_;

    /**
     * @brief Heap-order intervals for real leaves and their ancestors.
     */
    mutable std::vector<InstanceTransformBounds> tree_;
};

}  // namespace XOS::Nerion::Detail
#endif
