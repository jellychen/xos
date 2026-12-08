/**
 * @file instance-bounds-index.cc
 * @brief Maintain conservative transform intervals without visiting clean instance ranges again.
 */

#include "instance-bounds-index.h"

#include <glm/ext/matrix_common.hpp>
#include <glm/gtc/type_ptr.hpp>

#include <algorithm>
#include <bit>

namespace XOS::Nerion::Detail {
namespace {

/**
 * @brief Include another set of coefficient extrema in the receiving range.
 * @param result Current bound for the parent or leaf.
 * @param minimum Lower coefficient endpoints to include.
 * @param maximum Upper coefficient endpoints to include.
 */
void Extend(InstanceTransformBounds& result, const Matrix& minimum, const Matrix& maximum) {
    // Coefficients are independent intervals. Preserve extrema for rotations and shear as well.
    for (glm::length_t column = 0; column < 4; ++column) {
        result.minimum_[column] = glm::min(result.minimum_[column], minimum[column]);
        result.maximum_[column] = glm::max(result.maximum_[column], maximum[column]);
    }
}

}  // namespace

/**
 * @brief Size a complete binary tree once for a fixed-capacity source.
 * @param count Number of allocated instance slots, positive for all indexed arrays.
 */
InstanceBoundsIndex::InstanceBoundsIndex(std::size_t count)
    : leaves_(std::bit_ceil((count - 1) / leaf_capacity_ + 1)), tree_(2 * leaves_) {
}

/**
 * @brief Mark the edited leaf and the previously clean portion of its ancestor chain.
 * @param index Updated source slot, always within the original capacity.
 */
void InstanceBoundsIndex::Invalidate(std::size_t index) noexcept {
    for (auto node = leaves_ + index / leaf_capacity_; node && !tree_[node].dirty_; node /= 2) {
        tree_[node].dirty_ = true;
    }
}

/**
 * @brief Publish active subtrees before readers access their immutable bounds.
 * @param instances All allocated slots in original order.
 * @param activeCount Number of placements in the queried prefix.
 * @return Stable heap-order bounds for the complete subtrees in the prefix.
 */
std::span<const InstanceTransformBounds> InstanceBoundsIndex::Resolve(
    std::span<const MeshInstance> instances,
    std::size_t                   activeCount) const {
    const std::lock_guard lock{mutex_};
    RefreshPrefix(1, 0, Width(), instances, activeCount);
    return tree_;
}

/**
 * @brief Refresh complete active subtrees without visiting any inactive matrices.
 * @param index Heap-order node index.
 * @param first First authored slot in the subtree.
 * @param width Width of the subtree including any padding.
 * @param instances All allocated placements, stable throughout collection.
 * @param activeCount End of the real slot prefix being rendered.
 */
void InstanceBoundsIndex::RefreshPrefix(
    std::size_t                   index,
    std::size_t                   first,
    std::size_t                   width,
    std::span<const MeshInstance> instances,
    std::size_t                   activeCount) const noexcept {
    if (first >= activeCount || !tree_[index].dirty_) {
        return;
    }
    if (std::min(first + width, instances.size()) <= activeCount) {
        Refresh(index, first, width, instances);
        return;
    }
    // Do not publish a partial leaf as a bound for the full leaf. The culler will test its
    // remaining active slots directly, leaving the full leaf available to other readers.
    if (width > leaf_capacity_) {
        const auto half = width / 2;
        const auto left = 2 * index;
        RefreshPrefix(left, first, half, instances, activeCount);
        RefreshPrefix(left + 1, first + half, half, instances, activeCount);
    }
}

/**
 * @brief Resolve valid children first, then combine their bounds into a clean parent.
 * @param index Heap-order node index.
 * @param first First source slot available to this subtree.
 * @param width Width of the subtree in source slots.
 * @param instances Full source array used to omit padded leaves and slots.
 */
void InstanceBoundsIndex::Refresh(std::size_t index, std::size_t first, std::size_t width,
                                  std::span<const MeshInstance> instances) const noexcept {
    auto& result = tree_[index];
    if (!result.dirty_) {
        return;
    }
    if (width == leaf_capacity_) {
        // Rebuild the affected leaf so shrinking a previous extreme tightens later culling.
        result.minimum_ = result.maximum_ = glm::make_mat4(instances[first].matrix_.data());
        for (auto slot = first + 1; slot < std::min(first + width, instances.size()); ++slot) {
            const auto matrix = glm::make_mat4(instances[slot].matrix_.data());
            Extend(result, matrix, matrix);
        }
    } else {
        const auto half = width / 2;
        const auto left = 2 * index;
        Refresh(left, first, half, instances);
        result = tree_[left];
        // A tree with power-of-two capacity has no source matrices in the padded subtrees.
        if (first + half < instances.size()) {
            Refresh(left + 1, first + half, half, instances);
            Extend(result, tree_[left + 1].minimum_, tree_[left + 1].maximum_);
        }
    }
    result.dirty_ = false;
}

}  // namespace XOS::Nerion::Detail
