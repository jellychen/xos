/**
 * @file instance-bounds-index.h
 * @brief Retained transform hierarchy in original instance order.
 */

#ifndef NXR_RENDER_RENDERABLE_INSTANCE_BOUNDS_INDEX_H
#define NXR_RENDER_RENDERABLE_INSTANCE_BOUNDS_INDEX_H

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
     * @brief Mark each leaf touched by a contiguous edit, including a partial last leaf.
     * @param first First affected capacity slot.
     * @param count Number of affected slots within the source array.
     */
    void Invalidate(std::size_t first, std::size_t count) noexcept;

    /**
     * @brief Write validated origins and refresh complete, previously indexed leaves in one pass.
     * @param instances Fixed-capacity editable placements, detached from other owners.
     * @param first First affected capacity slot.
     * @param translations Nonempty contiguous range of finite local origins.
     * @param index Optional bounds retained by a source spanning more than one leaf.
     */
    static void WriteTranslations(
        std::span<MeshInstance> instances,
        std::size_t             first,
        std::span<const Vec3>   translations,
        InstanceBoundsIndex*    index) noexcept;

    /**
     * @brief Get the total span in slots represented by the root, including padding.
     * @return Root interval width. Children each cover half their parent's width.
     */
    [[nodiscard]] std::size_t Width() const noexcept {
        return leaves_ * leaf_capacity_;
    }

    /**
     * @brief Publish complete transform intervals for one active placement prefix.
     * @param instances Complete source array shared by all readers of this index.
     * @param activeCount Prefix length in slots, bounded by the source array size.
     * @return Borrowed heap-order tree. Read only nodes whose real slots are wholly active.
     * @details Nodes crossing the active prefix may still be dirty. Readers of different
     * prefixes share clean nodes without storing any view-specific bounds in the tree.
     */
    [[nodiscard]] std::span<const InstanceTransformBounds> Resolve(
        std::span<const MeshInstance> instances,
        std::size_t                   activeCount) const;

private:

    /**
     * @brief Mark the affected leaves and raise the dirty state of their parents.
     * @param first First affected capacity slot.
     * @param count Number of affected slots within the source array.
     * @param dirty Strength of the pending edit.
     */
    void InvalidateRange(
        std::size_t                    first,
        std::size_t                    count,
        InstanceTransformBounds::Dirty dirty) noexcept;

    /**
     * @brief Propagate a change upward until an equal or stronger edit is already pending.
     * @param leaf Zero-based leaf in source order.
     * @param dirty Strength of the pending edit.
     */
    void InvalidateLeaf(std::size_t leaf, InstanceTransformBounds::Dirty dirty) noexcept;

    /**
     * @brief Refresh the complete subtrees that cover the requested active prefix.
     * @param index Node offset in the tree buffer.
     * @param first Beginning of this subtree's authored slot interval.
     * @param width Width of the subtree including padded slots.
     * @param instances Complete source array, including inactive slots.
     * @param activeCount Number of active slots for this query.
     */
    void RefreshPrefix(
        std::size_t                   index,
        std::size_t                   first,
        std::size_t                   width,
        std::span<const MeshInstance> instances,
        std::size_t                   activeCount) const noexcept;

    /**
     * @brief Repair a dirty subtree, descending only into children with changed matrices.
     * @param index Node offset in the tree buffer.
     * @param first Beginning of the node's authored slot interval.
     * @param width Number of slots the node would cover without padding.
     * @param instances Complete fixed-capacity array remaining alive during resolution.
     */
    void Refresh(
        std::size_t                   index,
        std::size_t                   first,
        std::size_t                   width,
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
