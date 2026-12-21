/**
 * @file lod.cc
 * @brief Manages distance-ordered scene alternatives and manual selection.
 */

#include "lod.h"
#include "camera/projection.h"
#include "object-transform.h"

#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace XOS::Nerion {

/**
 * @brief Adopt a child and register its threshold, keeping an existing manual child selected.
 * @param object Shared child to adopt or update.
 * @param distance Authored minimum distance in world units.
 * @param hysteresis Fraction by which this threshold can decrease after activation.
 * @return The modified LOD.
 * @throws std::invalid_argument If the parameters are invalid or adoption would create a cycle.
 */
LOD& LOD::AddLevel(std::shared_ptr<Object3D> object, float distance, float hysteresis) {
    if (!object || !std::isfinite(distance) || !(hysteresis >= 0 && hysteresis <= 1)) {
        throw std::invalid_argument("Invalid NXR level object, distance or hysteresis");
    }
    distance = std::abs(distance);
    // Reserve before changing either parent. Insertion after a successful adoption cannot throw.
    auto        existing = std::ranges::find(levels_, object.get(), &LodLevel::object_);
    const auto* selected = manual_level_ ? levels_[*manual_level_].object_ : nullptr;
    if (existing == levels_.end()) {
        // Grow geometrically to keep setup linear when a scene registers many levels.
        if (levels_.size() == levels_.capacity()) {
            levels_.reserve(std::max<std::size_t>(1, levels_.size() * 2));
        }
        Add(object);
    } else {
        levels_.erase(existing);
    }
    // Insertion after equal thresholds preserves Three.js selection of the last authored tie.
    const auto position = std::ranges::upper_bound(levels_, distance, {}, &LodLevel::distance_);
    levels_.insert(position, LodLevel{object.get(), distance, hysteresis});
    const auto preserved = std::ranges::find(levels_, selected, &LodLevel::object_);
    manual_level_        = preserved == levels_.end()
                               ? std::nullopt
                               : std::optional<std::size_t>(preserved - levels_.begin());
    ++revision_;
    return *this;
}

/**
 * @brief Remove the first alternative authored at this threshold.
 * @param distance Exact nonnegative threshold to remove.
 * @return Whether an alternative with that threshold was detached.
 */
bool LOD::RemoveLevel(float distance) noexcept {
    if (!std::isfinite(distance)) {
        return false;
    }
    const auto found = std::ranges::lower_bound(levels_, distance, {}, &LodLevel::distance_);
    return found != levels_.end() && found->distance_ == distance && Remove(*found->object_);
}

/**
 * @brief Drop child metadata before base ownership releases the detached node.
 * @param child Node detached by Remove or by a different parent adopting it.
 */
void LOD::OnChildRemoved(const Object3D& child) noexcept {
    const auto found = std::ranges::find(levels_, &child, &LodLevel::object_);
    // Ordinary children have no threshold entry to invalidate.
    if (found == levels_.end()) {
        return;
    }
    const auto erased = std::size_t(found - levels_.begin());
    levels_.erase(found);
    if (manual_level_) {
        if (erased == *manual_level_) {
            manual_level_.reset();
        } else if (erased < *manual_level_) {
            --*manual_level_;
        }
    }
    ++revision_;
}

/**
 * @brief Cross outward thresholds in increasing order, lowering the active return threshold.
 * @param distance Eye distance after zoom normalization.
 * @param previous Previous level index or an out-of-range sentinel.
 * @param initialVisibility Whether to seed hysteresis from authored visibility for a first update.
 * @return Index of the selected alternative.
 */
std::size_t LOD::SelectIndex(double distance, std::size_t previous, bool initialVisibility)
    const noexcept {
    // The first alternative also covers distances below its authored threshold.
    std::size_t selected = 0;
    for (std::size_t index = 1; index < levels_.size(); ++index) {
        const auto&  level   = levels_[index];
        const bool   active  = index == previous || (initialVisibility && level.object_->visible_);
        const double minimum = double(level.distance_) * (active ? 1.0 - level.hysteresis_ : 1.0);
        if (!(distance >= minimum)) {
            break;
        }
        selected = index;
    }
    return selected;
}

/**
 * @brief Read a nominal distance selection without applying hysteresis.
 * @param distance Zoom-adjusted distance to this LOD.
 * @return Borrowed child, or null for an empty list.
 */
const Object3D* LOD::GetObjectForDistance(double distance) const noexcept {
    return levels_.empty() ? nullptr : levels_[SelectIndex(distance, levels_.size())].object_;
}

/**
 * @brief Store a validated explicit alternative.
 * @param index Ordered position in the alternative list.
 * @throws std::out_of_range If the index is invalid.
 */
void LOD::SetLevel(std::size_t index) {
    if (index >= levels_.size()) {
        throw std::out_of_range("Invalid NXR detail level index");
    }
    manual_level_ = index;
}

/**
 * @brief Measure manual LOD distance from the complete world transform.
 * @param camera Camera used by the manually controlled pass.
 */
void LOD::Update(const Camera& camera) {
    // A singleton already covers every distance and needs no ancestor lookup.
    if (levels_.size() > 1) {
        const auto  world = Detail::WorldTransform(*this);
        const auto& p     = world[3];
        manual_level_     = SelectIndex(
            CameraDistance(camera.Pose().eye_, {p.x, p.y, p.z}, camera.Zoom()),
            GetCurrentLevel(),
            !manual_level_);
    }
}

/**
 * @brief Use world origin and camera magnification for consistent distance thresholds.
 * @param eye World-space position of the camera.
 * @param origin World-space position of the LOD origin.
 * @param zoom Camera magnification.
 * @return Euclidean distance divided by camera zoom.
 */
double LOD::CameraDistance(Vec3 eye, Vec3 origin, float zoom) noexcept {
    return std::hypot(
               double(eye.x_) - origin.x_, double(eye.y_) - origin.y_, double(eye.z_) - origin.z_) /
           zoom;
}

}  // namespace XOS::Nerion
