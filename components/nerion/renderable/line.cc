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
    : material_(material), geometry_(std::move(geometry)) {
    if (!geometry_ || !geometry_->IsLine()) {
        throw std::invalid_argument("Line requires line geometry");
    }
    if (!geometry_->MorphTargets().empty()) {
        morph_weights_ = std::make_shared<MorphWeights>(geometry_->MorphTargets().size());
    }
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

}  // namespace XOS::Nerion
