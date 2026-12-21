/**
 * @file instance-culling.cc
 * @brief Bound groups of full affine placements for a shared deformed geometry extent.
 */

#include "instance-culling.h"
#include "instance-range-frustum.h"

#include "../core/parallel-work.h"

#include <glm/common.hpp>

#if defined(NXR_RENDER_NERION_PARALLEL)
#include <bit>
#include <cstdint>
#include <new>
#endif

namespace XOS::Nerion::Detail {

/**
 * @brief Check the first authored override against the active prefix.
 * @param mesh Source of the active count and sorted per-slot overrides.
 * @return True when a rendered slot needs independent Morph handling.
 */
bool InstanceCulling::HasActiveOverrides(const InstancedMesh& mesh) noexcept {
    const auto first = mesh.morph_overrides_.begin();
    return first != mesh.morph_overrides_.end() && first->first < mesh.Count();
}

/**
 * @brief Identify potential glTF siblings that use the same authored placement source.
 * @param mesh Mesh retaining the immutable placement data for this traversal.
 * @return True when more than one owner currently retains the data.
 */
bool InstanceCulling::SharesPlacements(const InstancedMesh& mesh) noexcept {
    return mesh.data_.use_count() > 1;
}

/**
 * @brief Evaluate separate visibility masks and compact their surviving bits in source order.
 * @param placements Consecutive placements using the same local geometry extent.
 * @param inherited Finite extent before each placement's model transform.
 * @param world Mesh-local to world transform applied to every placement.
 * @param frustum Camera that tests each candidate after composing the model matrix.
 * @return Surviving placement offsets, or no result when direct traversal is cheaper or safer.
 */
std::optional<InstanceCulling::Selection> InstanceCulling::SelectSlots(
    [[maybe_unused]] std::span<const MeshInstance> placements,
    [[maybe_unused]] const GeometryBounds&         inherited,
    [[maybe_unused]] const Matrix&                 world,
    [[maybe_unused]] const CameraFrustum&          frustum) {
#if defined(NXR_RENDER_NERION_PARALLEL)
    // Give each worker a run of masks large enough to amortize scheduling overhead.
    constexpr std::size_t kMinimumPlacements = 4096;
    constexpr std::size_t kMaskWidth         = 64;
    constexpr std::size_t kMasksPerTask      = 16;
    if (placements.size() >= kMinimumPlacements) {
        try {
            const auto                 maskCount = 1 + (placements.size() - 1) / kMaskWidth;
            std::vector<std::uint64_t> masks(maskCount);
            const InstanceRangeFrustum range{world, placements.front(), inherited, frustum};
            ParallelForRanges(
                std::size_t{0}, maskCount, kMasksPerTask, [&](std::size_t begin, std::size_t end) {
                    for (auto block = begin; block < end; ++block) {
                        const auto first = block * kMaskWidth;
                        const auto count = std::min(kMaskWidth, placements.size() - first);
                        auto       mask  = std::uint64_t{0};
                        // The reference range is immutable. Each worker produces independent masks.
                        for (std::size_t bit = 0; bit < count; ++bit) {
                            Matrix model;
                            if (range.Resolve(placements[first + bit], model)) {
                                mask |= std::uint64_t{1} << bit;
                            }
                        }
                        masks[block] = mask;
                    }
                });

            std::size_t count = 0;
            for (const auto mask : masks) {
                count += std::popcount(mask);
            }
            if (count == placements.size()) {
                // Every slot survived. Let the consumer use the contiguous source directly.
                return Selection{.all_visible_ = true};
            }
            Selection selection;
            selection.slots_.reserve(count);
            // Iterate only set bits. Disconnected visible slots still have stable draw order.
            for (std::size_t block = 0; block < maskCount; ++block) {
                auto mask = masks[block];
                while (mask) {
                    selection.slots_.push_back(block * kMaskWidth + std::countr_zero(mask));
                    mask &= mask - 1;
                }
            }
            return selection;
        } catch (const std::bad_alloc&) {
            // None of the draws have been committed yet. Direct traversal needs no masks.
            return std::nullopt;
        }
    }
#endif
    return std::nullopt;
}

/**
 * @brief Enclose all potential affine positions and test their expanded world bounds.
 * @param transforms Interval of local instance matrices.
 * @param local Local geometry minima and maxima after the inherited Morph blend.
 * @param world Owning node's world matrix, before applying the individual instance matrix.
 * @param frustum Padded visibility planes in world coordinates.
 * @return Explicit range coverage, or intersecting for unsafe arithmetic.
 * @pre The owning node's world transform is affine.
 */
CameraFrustum::Coverage InstanceCulling::Classify(
    const InstanceTransformBounds& transforms,
    const GeometryBounds&          local,
    const Matrix&                  world,
    const CameraFrustum&           frustum) noexcept {
    using Coverage = CameraFrustum::Coverage;
    const glm::dvec3 positionsLow{local.minimum_.x_, local.minimum_.y_, local.minimum_.z_};
    const glm::dvec3 positionsHigh{local.maximum_.x_, local.maximum_.y_, local.maximum_.z_};
    glm::dvec3       low{transforms.minimum_[3]};
    glm::dvec3       high{transforms.maximum_[3]};
    auto             magnitude   = glm::max(glm::abs(low), glm::abs(high));
    auto             matrixRange = magnitude;
    for (glm::length_t axis = 0; axis < 3; ++axis) {
        const glm::dvec3 a{transforms.minimum_[axis]};
        const glm::dvec3 b{transforms.maximum_[axis]};
        const auto       a0 = a * positionsLow[axis];
        const auto       a1 = a * positionsHigh[axis];
        const auto       b0 = b * positionsLow[axis];
        const auto       b1 = b * positionsHigh[axis];
        // Independent signed extrema may originate from separate slots, enclosing both of them.
        const auto minTerm = glm::min(glm::min(a0, a1), glm::min(b0, b1));
        const auto maxTerm = glm::max(glm::max(a0, a1), glm::max(b0, b1));
        low += minTerm;
        high += maxTerm;
        magnitude += glm::max(glm::abs(minTerm), glm::abs(maxTerm));
        matrixRange += glm::max(glm::abs(a), glm::abs(b));
    }

    glm::dvec3 worldLow{world[3]};
    glm::dvec3 worldHigh       = worldLow;
    auto       worldMagnitude  = glm::abs(worldLow);
    auto       matrixMagnitude = worldMagnitude;
    auto       worldScale      = worldMagnitude;
    for (glm::length_t axis = 0; axis < 3; ++axis) {
        const glm::dvec3 column{world[axis]};
        const auto       first    = column * low[axis];
        const auto       last     = column * high[axis];
        const auto       absolute = glm::abs(column);
        worldLow += glm::min(first, last);
        worldHigh += glm::max(first, last);
        worldMagnitude += absolute * magnitude[axis];
        matrixMagnitude += absolute * matrixRange[axis];
        worldScale += absolute;
    }

    // Bound differences between interval evaluation and the rounded (world * instance) matrix.
    // Use the sum of magnitudes even when the corresponding position terms nearly cancel.
    constexpr double kRoundoff     = 64.0 * std::numeric_limits<float>::epsilon();
    constexpr double kNormal       = std::numeric_limits<float>::min();
    const auto       positionScale = glm::max(glm::abs(positionsLow), glm::abs(positionsHigh));
    const double     input         = 1 + positionScale.x + positionScale.y + positionScale.z;
    const auto       error         = kRoundoff * (1.0 + worldMagnitude) +
                       64.0 * kNormal * (1.0 + worldScale + magnitude + input * worldScale);
    const auto       budget = glm::max(worldMagnitude + error, matrixMagnitude);
    constexpr double kLimit = std::numeric_limits<float>::max() / 16.0;
    if (!(budget.x < kLimit && budget.y < kLimit && budget.z < kLimit)) {
        return Coverage::INTERSECTING;
    }
    worldLow -= error;
    worldHigh += error;
    const auto           center = (worldLow + worldHigh) * 0.5;
    const GeometryBounds box{
        { float(worldLow.x),  float(worldLow.y),  float(worldLow.z)},
        {float(worldHigh.x), float(worldHigh.y), float(worldHigh.z)},
        {   float(center.x),    float(center.y),    float(center.z)}
    };
    // Later clip multiplication can regroup sums that canceled in world space.
    return frustum.ClassifyWorld(box, budget);
}

}  // namespace XOS::Nerion::Detail
