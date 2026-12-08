/**
 * @file instance-culling.cc
 * @brief Bound groups of full affine placements for a shared deformed geometry extent.
 */

#include "instance-culling.h"

#include <glm/common.hpp>

namespace XOS::Nerion::Detail {

/**
 * @brief Reuse the placement hierarchy's root decision for one inherited-pose batch.
 * @param mesh Source of the active prefix and per-slot pose overrides.
 * @param inherited Local geometry bounds after inherited deformation.
 * @param world Local-to-world transform applied before the individual placements.
 * @param frustum Camera culling volume, or null when placements must all be kept.
 * @return Entire active prefix when it needs neither fine culling nor slot-specific poses.
 */
std::span<const MeshInstance> InstanceCulling::SharedPlacements(
    const InstancedMesh&  mesh,
    const GeometryBounds* inherited,
    const Matrix&         world,
    const CameraFrustum*  frustum) {
    const auto placements = mesh.Instances();
    const auto override   = mesh.morph_overrides_.begin();
    if (override != mesh.morph_overrides_.end() && override->first < placements.size()) {
        // An explicit position or color pose must still be resolved for its own slot.
        return {};
    }
    if (!frustum || !inherited) {
        return placements;
    }
    const auto* index = mesh.data_->bounds_.get();
    // The root covers inactive slots too. Its inside result is conservative for any prefix.
    if (index && Classify(index->Resolve(mesh.data_->Instances())[1], *inherited, world, *frustum) ==
                     CameraFrustum::Coverage::INSIDE) {
        return placements;
    }
    return {};
}

/**
 * @brief Enclose all potential affine positions and test their expanded world bounds.
 * @param transforms Interval of local instance matrices.
 * @param local Local geometry minima and maxima after the inherited Morph blend.
 * @param world Owning node's world matrix, before applying the individual instance matrix.
 * @param frustum Padded visibility planes in world coordinates.
 * @return Explicit range coverage, or intersecting for unsafe arithmetic.
 */
CameraFrustum::Coverage InstanceCulling::Classify(
    const InstanceTransformBounds& transforms, const GeometryBounds& local,
    const Matrix& world, const CameraFrustum& frustum) noexcept {
    using Coverage = CameraFrustum::Coverage;
    // Explicit node matrices can be projective. Such draws use the original per-slot tests.
    if (world[0].w != 0 || world[1].w != 0 || world[2].w != 0 || world[3].w != 1) {
        return Coverage::INTERSECTING;
    }

    const glm::dvec3 positionsLow{local.minimum_.x_, local.minimum_.y_, local.minimum_.z_};
    const glm::dvec3 positionsHigh{local.maximum_.x_, local.maximum_.y_, local.maximum_.z_};
    glm::dvec3       low{transforms.minimum_[3]};
    glm::dvec3       high{transforms.maximum_[3]};
    auto             magnitude   = glm::max(glm::abs(low), glm::abs(high));
    auto             matrixRange = magnitude;
    for (glm::length_t axis = 0; axis < 3; ++axis) {
        const glm::dvec3 a{transforms.minimum_[axis]};
        const glm::dvec3 b{transforms.maximum_[axis]};
        const auto a0   = a * positionsLow[axis];
        const auto a1   = a * positionsHigh[axis];
        const auto b0   = b * positionsLow[axis];
        const auto b1   = b * positionsHigh[axis];
        // Independent signed extrema may originate from separate slots, enclosing both of them.
        const auto minTerm = glm::min(glm::min(a0, a1), glm::min(b0, b1));
        const auto maxTerm = glm::max(glm::max(a0, a1), glm::max(b0, b1));
        low         += minTerm;
        high        += maxTerm;
        magnitude   += glm::max(glm::abs(minTerm), glm::abs(maxTerm));
        matrixRange += glm::max(glm::abs(a), glm::abs(b));
    }

    glm::dvec3 worldLow{world[3]};
    glm::dvec3 worldHigh = worldLow;
    auto       worldMagnitude = glm::abs(worldLow);
    auto       matrixMagnitude = worldMagnitude;
    auto       worldScale = worldMagnitude;
    for (glm::length_t axis = 0; axis < 3; ++axis) {
        const glm::dvec3 column{world[axis]};
        const auto first     = column * low[axis];
        const auto last      = column * high[axis];
        const auto absolute  = glm::abs(column);
        worldLow        += glm::min(first, last);
        worldHigh       += glm::max(first, last);
        worldMagnitude  += absolute * magnitude[axis];
        matrixMagnitude += absolute * matrixRange[axis];
        worldScale      += absolute;
    }

    // Bound differences between interval evaluation and the rounded (world * instance) matrix.
    // Use the sum of magnitudes even when the corresponding position terms nearly cancel.
    constexpr double kRoundoff = 64.0 * std::numeric_limits<float>::epsilon();
    constexpr double kNormal = std::numeric_limits<float>::min();
    const auto positionScale = glm::max(glm::abs(positionsLow), glm::abs(positionsHigh));
    const double input = 1 + positionScale.x + positionScale.y + positionScale.z;
    const auto error = kRoundoff * (1.0 + worldMagnitude) +
                       64.0 * kNormal * (1.0 + worldScale + magnitude + input * worldScale);
    const auto budget = glm::max(worldMagnitude + error, matrixMagnitude);
    constexpr double kLimit = std::numeric_limits<float>::max() / 16.0;
    if (!(budget.x < kLimit && budget.y < kLimit && budget.z < kLimit)) {
        return Coverage::INTERSECTING;
    }
    worldLow  -= error;
    worldHigh += error;
    const auto center = (worldLow + worldHigh) * 0.5;
    const GeometryBounds box{
        {float(worldLow.x), float(worldLow.y), float(worldLow.z)},
        {float(worldHigh.x), float(worldHigh.y), float(worldHigh.z)},
        {float(center.x), float(center.y), float(center.z)}};
    // Later clip multiplication can regroup sums that canceled in world space.
    return frustum.ClassifyWorld(box, budget);
}

}  // namespace XOS::Nerion::Detail
