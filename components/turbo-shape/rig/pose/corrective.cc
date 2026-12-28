/**
 * @file corrective.cc
 * @brief Fits posed edits in a driver-relative frame while retaining rest geometry.
 */

#include "corrective.h"

#include "rig/state.h"

#include <algorithm>
#include <cmath>

namespace XOS::TS::Rig {

/**
 * @brief Fits a corrective shape to the current bone rotation without changing the rest shape.
 * @param bone Driver with a nonidentity local rotation.
 * @param positions Desired posed positions in mesh coordinates.
 * @param radius Angular support in radians, no larger than the distance to rest.
 * @return Failure for an invalid driver, shape or support.
 */
Result Session::SetCorrective(BoneId bone, std::span<const glm::vec3> positions, double radius) {
    if (const auto ready = CheckIdle(); !ready) {
        return ready;
    }
    if (bone >= current_->bones_.size() || positions.size() != current_->rows_.size()) {
        return {Status::INVALID};
    }

    /*
     * A correction cannot reach into the rest orientation. Omit the previous
     * correction for this driver so repeated fitting does not double its effect.
     */
    const auto&  rotation = (*current_->evaluated_)[bone].rotation_;
    const double angle =
        2 * std::atan2(std::hypot(rotation.x, rotation.y, rotation.z), std::abs(rotation.w));
    if (!(radius > 0 && radius <= angle * (1 + 1e-14))) {
        return {Status::INVALID};
    }
    glm::dmat3 basis(1);
    const auto base = Detail::Evaluate(*current_, bone, &basis);
    if (!base) {
        return {Status::INVALID};
    }
    const auto inverse = glm::inverse(basis);
    auto       offsets = std::make_shared<std::vector<glm::dvec3>>(positions.size());
    for (size_t i = 0; i < positions.size(); ++i) {
        (*offsets)[i] = inverse * (glm::dvec3(positions[i]) - glm::dvec3(base->GetPosition(i)));
    }
    auto next           = std::make_shared<Detail::State>(*current_);
    next->shapes_[bone] = {rotation, std::min(angle, radius), offsets};
    return Publish(next);
}

/**
 * @brief Removes the corrective for a driver.
 * @param bone Driver index.
 * @return Failure if no corrective exists.
 */
Result Session::ClearCorrective(BoneId bone) {
    if (const auto ready = CheckIdle(); !ready) {
        return ready;
    }
    if (bone >= current_->shapes_.size() || !current_->shapes_[bone].offsets_) {
        return {Status::INVALID};
    }
    auto next           = std::make_shared<Detail::State>(*current_);
    next->shapes_[bone] = {};
    return Publish(next);
}

}
