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
    InvalidateLeaf(index / leaf_capacity_, InstanceTransformBounds::Dirty::MATRIX);
}

/**
 * @brief Invalidate a range without traversing one ancestor chain per matrix.
 * @param first First changed slot in the fixed array.
 * @param count Number of consecutive changed slots.
 */
void InstanceBoundsIndex::Invalidate(std::size_t first, std::size_t count) noexcept {
    InvalidateRange(first, count, InstanceTransformBounds::Dirty::MATRIX);
}

/**
 * @brief Update origins and bound indexed leaves while the compact source stream is hot.
 * @param instances Detached, fixed-capacity placement storage.
 * @param first First edited slot, with the entire validated range inside the array.
 * @param translations New local origins in slot order.
 * @param index Retained bounds when available. Small arrays need only the scatter writes.
 */
void InstanceBoundsIndex::WriteTranslations(
    std::span<MeshInstance> instances,
    std::size_t             first,
    std::span<const Vec3>   translations,
    InstanceBoundsIndex*    index) noexcept {
    using Dirty = InstanceTransformBounds::Dirty;
    while (!translations.empty()) {
        const auto leaf      = first / leaf_capacity_;
        const auto leafStart = leaf * leaf_capacity_;
        const auto leafSize  = std::min(leaf_capacity_, instances.size() - leafStart);
        const auto count     = index ? std::min(leafSize - (first - leafStart), translations.size())
                                     : translations.size();
        const auto positions = translations.first(count);
        const auto slots     = instances.subspan(first, count);
        const auto write     = [&](std::size_t i) {
            const auto& origin = positions[i];
            auto&       matrix = slots[i].matrix_;
            matrix[12]         = origin.x_;
            matrix[13]         = origin.y_;
            matrix[14]         = origin.z_;
            return glm::vec3{origin.x_, origin.y_, origin.z_};
        };
        if (index) {
            index->InvalidateLeaf(leaf, Dirty::TRANSLATION);
        }
        // A complete overwrite defines exact new extrema, including a short final leaf.
        // Partial leaves and leaves with pending basis edits still require their original data.
        auto* bound = index ? &index->tree_[index->leaves_ + leaf] : nullptr;
        if (bound && count == leafSize && bound->dirty_ == Dirty::TRANSLATION) {
            auto minimum = write(0);
            auto maximum = minimum;
            for (std::size_t i = 1; i < count; ++i) {
                const auto value = write(i);
                minimum          = glm::min(minimum, value);
                maximum          = glm::max(maximum, value);
            }
            // InstanceData validates the affine homogeneous row before publishing a matrix.
            bound->minimum_[3] = glm::vec4(minimum, 1);
            bound->maximum_[3] = glm::vec4(maximum, 1);
            bound->dirty_      = Dirty::CLEAN;
        } else {
            for (std::size_t i = 0; i < count; ++i) {
                write(i);
            }
        }
        first += count;
        translations = translations.subspan(count);
    }
}

/**
 * @brief Visit each intersecting leaf once, including a partially affected leaf.
 * @param first First changed slot in the fixed array.
 * @param count Number of consecutive changed slots.
 * @param dirty Strength of the invalidation for the changed interval.
 */
void InstanceBoundsIndex::InvalidateRange(
    std::size_t                    first,
    std::size_t                    count,
    InstanceTransformBounds::Dirty dirty) noexcept {
    if (count == 0) {
        return;
    }
    // The last affected slot can sit in an incomplete final leaf.
    const auto lastLeaf = (first + count - 1) / leaf_capacity_;
    for (auto leaf = first / leaf_capacity_; leaf <= lastLeaf; ++leaf) {
        InvalidateLeaf(leaf, dirty);
    }
}

/**
 * @brief Retain the strongest pending edit at each level of the tree.
 * @param leaf Zero-based leaf corresponding to the edited slots.
 * @param dirty Strength of the invalidation to propagate.
 */
void InstanceBoundsIndex::InvalidateLeaf(
    std::size_t                    leaf,
    InstanceTransformBounds::Dirty dirty) noexcept {
    // All ancestors of an already dirty node have been marked at least as strongly.
    for (auto node = leaves_ + leaf; node && tree_[node].dirty_ < dirty; node /= 2) {
        tree_[node].dirty_ = dirty;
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
    if (first >= activeCount || tree_[index].dirty_ == InstanceTransformBounds::Dirty::CLEAN) {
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
void InstanceBoundsIndex::Refresh(
    std::size_t                   index,
    std::size_t                   first,
    std::size_t                   width,
    std::span<const MeshInstance> instances) const noexcept {
    using Dirty  = InstanceTransformBounds::Dirty;
    auto& result = tree_[index];
    if (result.dirty_ == Dirty::CLEAN) {
        return;
    }
    if (width == leaf_capacity_) {
        // Replace extrema starting from a real slot so a shrinking interval tightens culling.
        const auto end = std::min(first + width, instances.size());
        if (result.dirty_ == Dirty::TRANSLATION) {
            auto minimum = glm::make_vec4(instances[first].matrix_.data() + 12);
            auto maximum = minimum;
            for (auto slot = first + 1; slot < end; ++slot) {
                const auto translation = glm::make_vec4(instances[slot].matrix_.data() + 12);
                minimum                = glm::min(minimum, translation);
                maximum                = glm::max(maximum, translation);
            }
            result.minimum_[3] = minimum;
            result.maximum_[3] = maximum;
        } else {
            result.minimum_ = result.maximum_ = glm::make_mat4(instances[first].matrix_.data());
            for (auto slot = first + 1; slot < end; ++slot) {
                const auto matrix = glm::make_mat4(instances[slot].matrix_.data());
                Extend(result, matrix, matrix);
            }
        }
    } else {
        const auto half = width / 2;
        const auto left = 2 * index;
        Refresh(left, first, half, instances);
        const bool hasRight = first + half < instances.size();
        if (hasRight) {
            Refresh(left + 1, first + half, half, instances);
        }
        const auto& a = tree_[left];
        if (result.dirty_ == Dirty::TRANSLATION) {
            // A translation-only subtree already has exact basis extrema at every level.
            result.minimum_[3] =
                hasRight ? glm::min(a.minimum_[3], tree_[left + 1].minimum_[3]) : a.minimum_[3];
            result.maximum_[3] =
                hasRight ? glm::max(a.maximum_[3], tree_[left + 1].maximum_[3]) : a.maximum_[3];
        } else {
            result = a;
            if (hasRight) {
                Extend(result, tree_[left + 1].minimum_, tree_[left + 1].maximum_);
            }
        }
    }
    result.dirty_ = Dirty::CLEAN;
}

}  // namespace XOS::Nerion::Detail
