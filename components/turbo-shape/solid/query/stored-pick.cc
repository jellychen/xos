/**
 * @file stored-pick.cc
 * @brief Rechecks saved topology selections on an immutable body.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#include "body-query.h"
#include "face-index.h"

#include "solid/nurbs/homogeneous.h"

#include <algorithm>
#include <cmath>
#include <glm/geometric.hpp>

namespace XOS::TS::Solid {

/**
 * @brief Computes the size once, including a cached failure on unbounded geometry.
 * @return Euclidean diagonal of the body bounds.
 */
std::optional<double> Detail::FaceIndex::Diagonal() const {
    std::call_once(diagonal_once_, [this] {
        if (const auto box = body_.Bounds(1.e-9, false)) {
            const double size = glm::distance(box->first, box->second);
            if (std::isfinite(size)) {
                diagonal_ = size;
            }
        }
    });
    return diagonal_;
}

namespace {

/**
 * @brief Combines absolute, relative and record tolerances for a saved pick.
 * @param index Immutable query data.
 * @param tolerance Tolerance carried by the source record.
 * @return Allowed spatial error or no value on invalid input.
 */
std::optional<double> Allowance(const Detail::FaceIndex& index, double tolerance) {
    if (!std::isfinite(tolerance) || tolerance < 0.) {
        return {};
    }
    const auto size = index.Diagonal();
    if (!size) {
        return {};
    }
    return std::max({*size * 1.e-3, 1.e-3, tolerance});
}

}

/**
 * @brief Tests only the requested trim, including its interior loops.
 * @param face Face index.
 * @param point Recorded position.
 * @param recordTolerance Saved model tolerance.
 * @return Whether this face still contains the pick within the allowance.
 */
std::optional<bool>
BodyQuery::StoredFace(std::size_t face, glm::dvec3 point, double recordTolerance) const {
    if (!index_ || face >= index_->normals_.size() || !index_->Exact(face) ||
        !Detail::Finite(point)) {
        return {};
    }
    const auto tolerance = Allowance(*index_, recordTolerance);
    if (!tolerance) {
        return {};
    }
    return PointOnFace(face, point, *tolerance).has_value();
}

/**
 * @brief Measures the point against the selected edge over its native interval.
 * @param edge Edge index.
 * @param point Recorded position.
 * @param recordTolerance Saved model tolerance.
 * @return Whether the nearest point lies within the allowance.
 */
std::optional<bool>
BodyQuery::StoredEdge(std::size_t edge, glm::dvec3 point, double recordTolerance) const {
    if (!index_ || edge >= index_->body_.Shell().edges_.size() || !Detail::Finite(point)) {
        return {};
    }
    const auto tolerance = Allowance(*index_, recordTolerance);
    if (!tolerance) {
        return {};
    }
    const auto distance = EdgeDistance(edge, point);
    if (!distance) {
        return {};
    }
    return *distance <= *tolerance;
}

}
