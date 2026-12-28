/**
 * @file collapsed-triangle.h
 * @brief Limit inspection recovery to provably collapsed source triangles.
 */

#ifndef APP_SR3D_MODEL_COLLAPSED_TRIANGLE_H
#define APP_SR3D_MODEL_COLLAPSED_TRIANGLE_H

#include "project-part.h"

namespace XOS::Sr3d::Detail {

/**
 * @brief Require one-to-one correspondence between inspected faces and editable polygons.
 * @param part Immutable source in its original local coordinates.
 * @return True only for a plain editable mesh with no dependent stack or channels.
 */
[[nodiscard]] inline bool CanFilterTriangles(const ProjectPart& part) noexcept {
    const auto& version = part.version_;
    return part.cage_ && !part.cage_->channels_ && !part.locked_ && !part.reference_ &&
           !part.generator_ && (!version || (!version->level_ && !version->levels_ &&
                                             !version->tiles_ && !version->sculpt_ &&
                                             !version->surface_ && !version->text_ &&
                                             !version->rig_));
}

/**
 * @brief Check positions before world-space rounding. Never threshold a thin triangle.
 * @param cage Indexed polygons with validated face offsets and vertex IDs.
 * @param face Source polygon index.
 * @return True only for a triangle with two exactly equal local positions.
 */
[[nodiscard]] inline bool HasCoincidentCorners(const Cage& cage, std::size_t face) noexcept {
    const auto ring = cage.Face(face);
    if (ring.size() != 3) {
        return false;
    }
    const auto& a = cage.points_[ring[0]];
    const auto& b = cage.points_[ring[1]];
    const auto& c = cage.points_[ring[2]];
    return a == b || b == c || c == a;
}

}

#endif
