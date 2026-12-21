/**
 * @file line.cc
 * @brief Owns one line instance's material, geometry and animation state.
 */

#include "line.h"

#include <algorithm>
#include <stdexcept>
#include <utility>

namespace XOS::Nerion {

/**
 * @brief Store the immutable streams and create influence state only for morphable lines.
 * @param geometry Shared line geometry covering segments or a connected path.
 * @param material Per-instance unlit shading parameters.
 * @throws std::invalid_argument If the supplied geometry cannot be drawn as a line.
 */
Line::Line(std::shared_ptr<const Geometry> geometry, const LineBasicMaterial& material)
    : material_(material) {
    SetGeometry(geometry);
}

/**
 * @brief Publish compatible streams and matching morph weights in one edit.
 * @param geometry Immutable line data retained until the next replacement.
 * @throws std::invalid_argument If the geometry cannot be drawn as a line.
 */
void Line::SetGeometry(const std::shared_ptr<const Geometry>& geometry) {
    if (!geometry || !geometry->IsLine()) {
        throw std::invalid_argument("Line requires line geometry");
    }
    /*
     * Rebinding the same source preserves a running animation. Allocate before
     * publishing either field so a failed edit leaves the old line drawable.
     */
    if (geometry == geometry_) {
        return;
    }
    std::shared_ptr<MorphWeights> weights;
    if (!geometry->MorphTargets().empty()) {
        weights = std::make_shared<MorphWeights>(geometry->MorphTargets().size());
    }
    geometry_      = geometry;
    morph_weights_ = std::move(weights);
}

/**
 * @brief Resolve an authoring name using the shared target storage.
 * @param name Case-sensitive authored name.
 * @return Target index when found.
 */
std::optional<std::size_t> Line::GetMorphTargetIndex(std::string_view name) const noexcept {
    const auto targets = geometry_->MorphTargets();
    const auto found   = std::ranges::find(targets, name, &MorphTarget::name_);
    return found == targets.end() ? std::nullopt
                                  : std::optional<std::size_t>(found - targets.begin());
}

/**
 * @brief Apply a single target influence to this instance.
 * @param target Zero-based target index.
 * @param weight Finite relative weight supplied by the application.
 * @throws std::out_of_range If the line lacks the requested target.
 */
void Line::SetMorphWeight(std::size_t target, float weight) {
    if (!morph_weights_) {
        throw std::out_of_range("Line has no morph targets");
    }
    morph_weights_->Set(target, weight);
}

/**
 * @brief Share weights with other primitives belonging to one animated node.
 * @param weights State addressing the same number of targets as this line.
 * @throws std::invalid_argument If no compatible state was supplied.
 */
void Line::SetMorphWeights(const std::shared_ptr<MorphWeights>& weights) {
    if (!weights || weights->Values().size() != geometry_->MorphTargets().size()) {
        throw std::invalid_argument("Morph weights must match line geometry");
    }
    morph_weights_ = weights;
}

/**
 * @brief Resolve the authored name before changing the current pose.
 * @param name Case-sensitive target name.
 * @param weight Finite influence for the selected target.
 */
void Line::SetMorphWeight(std::string_view name, float weight) {
    const auto index = GetMorphTargetIndex(name);
    if (!index) {
        throw std::out_of_range("Unknown Line morph target");
    }
    SetMorphWeight(*index, weight);
}

}  // namespace XOS::Nerion
