/**
 * @file curve-tessellate.cc
 * @brief Curve tessellate for geometry primitives.
 */

#include "curve-tessellate.h"

namespace XOS::TS::Math3D {

/**
 * @brief Provides the ordered control points.
 * @return Borrowed points reference, valid while the underlying storage is unchanged.
 */
const std::vector<glm::vec3>& CurveTessellate::Points() const {
    return points_;
}

/**
 * @brief Checks whether the curve tessellate contains no elements.
 * @return True when the active range is empty.
 */
bool CurveTessellate::Empty() const {
    return points_.empty();
}

/**
 * @brief Discards the current contents.
 */
void CurveTessellate::Clear() {
    points_.clear();
}

/**
 * @brief Generates triangles for the supplied polygon boundary.
 * @param bezier Bezier.
 * @param tolerance Maximum accepted geometric error.
 * @param maxLevel Max level.
 */
void CurveTessellate::Tessellate(const CurveBezier& bezier, float tolerance, size_t maxLevel) {
    max_level_ = maxLevel;
    tolerance_ = tolerance;
    PushPoint(bezier.points_[0]);
    InnerTesselate(bezier, 0);
    PushPoint(bezier.points_[3]);
}

/**
 * @brief Pushes the point.
 * @param point Point in model coordinates.
 */
void CurveTessellate::PushPoint(const glm::vec3& point) {
    if (!points_.empty() && XOS::TS::Math::Equals(points_.back(), point)) {
    } else {
        points_.emplace_back(point);
    }
}

/**
 * @brief Performs the inner tesselate step for geometry.
 * @param bezier Bezier.
 * @param level Refinement or hierarchy level.
 */
void CurveTessellate::InnerTesselate(const CurveBezier& bezier, size_t level) {
    if (level >= max_level_) {
        return;
    }

    if (tolerance_ <= 0 || XOS::TS::Base::IsZero(tolerance_)) {
        if (level == max_level_ - 1) {
            PushPoint(bezier.points_[3]);
            return;
        }
    } else {
        const auto& a     = bezier.points_[0];
        const auto& b     = bezier.points_[3];
        const auto& c     = bezier.points_[1];
        const auto& d     = bezier.points_[2];
        auto        ac    = c - a;
        auto        ab    = b - a;
        auto        bd    = d - b;
        auto        acXAb = glm::cross(ac, ab);
        auto        bdXAb = glm::cross(bd, ab);
        if (acXAb.x * acXAb.x + acXAb.y * acXAb.y + bdXAb.x * bdXAb.x + bdXAb.y * bdXAb.y <
            tolerance_ * (ab.x * ab.x + ab.y * ab.y)) {
            PushPoint(b);
            return;
        }
    }

    CurveBezier c0, c1;
    bezier.Split(c0, c1);
    InnerTesselate(c0, level + 1);
    InnerTesselate(c1, level + 1);
}

}
