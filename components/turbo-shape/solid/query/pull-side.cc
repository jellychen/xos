/**
 * @file pull-side.cc
 * @brief Classifies polyhedral draft directions and parting planes.
 * @details Adapts SolidCore pull_side, same_surface and normal_cone. See solid/NOTICE.
 */

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

#include "body-query.h"
#include "face-index.h"

#include "solid/curve/span-gap.h"
#include "solid/datum/points.h"
#include "solid/nurbs/homogeneous.h"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace XOS::TS::Solid {

namespace {
using Point = glm::dvec3;

/**
 * @brief SolidCore threshold for parallel and perpendicular classifications.
 */
constexpr double kSquare = 1.e-6;

/**
 * @brief Represents an oriented plane by its nearest point to the origin.
 */
struct Support {
    /**
     * @brief Plane location and normalized direction.
     */
    Point point_, normal_;
};

/**
 * @brief Converts an indexed outward normal to the analytic surface record.
 * @param index Immutable planar face data.
 * @param face Index of the support.
 * @return Oriented plane in world coordinates.
 */
Support ReadPlane(const Detail::FaceIndex& index, std::size_t face) noexcept {
    const auto n = index.normals_[face];
    return {n * glm::dot(index.Plane(face)->origin_, n), *UnitDirection(n)};
}

/**
 * @brief Checks both projection directions over all eight corners, including roundoff.
 * @param a First unit support.
 * @param b Second unit support.
 * @param tolerance Allowed gap in model units.
 * @param box World limits of the snapshot.
 * @return True when the two supports agree throughout the box.
 */
bool PlanesAgree(
    const Support&              a,
    const Support&              b,
    double                      tolerance,
    const std::array<Point, 2>& box) noexcept {
    if (a.point_ == b.point_ && a.normal_ == b.normal_) {
        return true;
    }
    const double alignment = glm::dot(a.normal_, b.normal_);
    for (unsigned mask = 0; mask < 8; ++mask) {
        const Point  corner(box[mask & 1].x, box[(mask >> 1) & 1].y, box[mask >> 2].z);
        const auto   u = corner - a.point_, v = corner - b.point_;
        const double left = glm::dot(u, a.normal_), right = glm::dot(v, b.normal_);
        const double noise = Detail::Gamma(27) * (glm::length(u) + glm::length(v));
        if (!(std::abs(left - right * alignment) + noise <= tolerance &&
              std::abs(right - left * alignment) + noise <= tolerance)) {
            return false;
        }
    }
    return true;
}

/**
 * @brief Looks for material below an opposing face and above the parting plane.
 * @param query Immutable source query.
 * @param index Face data for the same snapshot.
 * @param face Opposing planar face.
 * @param plane Normalized pull frame.
 * @param tolerance Parting distance.
 * @param scale Body diagonal in model units.
 * @return True for a floor beyond the starting contact, or no value on ray failure.
 */
std::optional<bool> Overhang(
    const BodyQuery&         query,
    const Detail::FaceIndex& index,
    std::size_t              face,
    const Support&           plane,
    double                   tolerance,
    double                   scale) {
    const Point d = plane.normal_;
    if (glm::dot(index.normals_[face], d) > -1. + kSquare) {
        return false;
    }
    const auto at = index.Foot(face, ReadPlane(index, face).point_);
    if (glm::dot(at - plane.point_, d) <= tolerance) {
        return false;
    }

    /*
     * Coincident boundary hits at the starting face cannot form a floor.
     */
    const auto hits = query.Ray(at, -d, query.ZoneTolerance());
    if (!hits) {
        return {};
    }
    double own = 0.;
    for (const auto& hit : *hits) {
        if (hit.face_ == face) {
            own = std::max(own, hit.distance_);
        }
    }
    const double cutoff = own + std::max(1.e-9, scale * 1.e-9);
    for (const auto& hit : *hits) {
        if (hit.distance_ > cutoff && hit.face_ != face &&
            glm::dot(hit.point_ - plane.point_, d) > tolerance &&
            glm::dot(index.normals_[hit.face_], d) > kSquare) {
            return true;
        }
    }
    return false;
}
}

/**
 * @brief Finds all planar faces matching the pull plane over the body box.
 * @param origin Starting plane point.
 * @param direction Proposed pull.
 * @param tolerance Nonnegative plane gap.
 * @return Orientation counts or no value for invalid or unsupported input.
 */
std::optional<PullPlane>
BodyQuery::FacesOnPullPlane(Point origin, Point direction, double tolerance) const noexcept {
    const auto d = UnitDirection(direction);
    if (!index_ || !index_->polygon_bounds_ || !d || !Detail::Finite(origin) ||
        !(tolerance >= 0. && std::isfinite(tolerance))) {
        return {};
    }
    const Support parting{origin, *UnitDirection(*d)};
    PullPlane     result;
    for (std::size_t i = 0; i < index_->normals_.size(); ++i) {
        if (PlanesAgree(ReadPlane(*index_, i), parting, tolerance, *index_->polygon_bounds_)) {
            const double sense = glm::dot(index_->normals_[i], *d);
            ++result.count_;
            result.along_ += sense > 0.;
            result.against_ += sense < 0.;
        }
    }
    return result;
}

/**
 * @brief Computes planar orientation, outward normal cone and reverse-ray obstructions.
 * @param origin Starting plane point.
 * @param direction Proposed pull.
 * @param tolerance Nonnegative distance from the starting plane.
 * @return Facts ordered by face number or no value on failure.
 */
std::optional<std::vector<PullFace>>
BodyQuery::PullSideFacts(Point origin, Point direction, double tolerance) const {
    const auto d = UnitDirection(direction);
    if (!index_ || !index_->polygon_bounds_ || !d || !Detail::Finite(origin) ||
        !(tolerance >= 0. && std::isfinite(tolerance))) {
        return {};
    }
    const auto&  box  = *index_->polygon_bounds_;
    const double size = glm::distance(box[0], box[1]);
    if (!std::isfinite(size)) {
        return {};
    }
    const double          planeTolerance = 1.e-7 * std::max(size, 1.);
    const Point           axis = *UnitDirection(*d), ray = *d / glm::length(*d);
    const auto            count = index_->normals_.size();
    std::vector<Support>  planes;
    std::vector<PullFace> faces(count);
    planes.reserve(count);

    /*
     * Compare only against group leaders to avoid drifting across a chain
     * of near coincidences. Two planar supports never form a round tangent.
     */
    for (std::size_t i = 0; i < count; ++i) {
        const auto support = ReadPlane(*index_, i);
        planes.push_back(support);
        auto& face  = faces[i];
        face.plane_ = i;
        for (std::size_t j = 0; j < i; ++j) {
            if (faces[j].plane_ == j && PlanesAgree(support, planes[j], planeTolerance, box)) {
                face.plane_ = j;
                break;
            }
        }
        if (std::abs(glm::dot(support.normal_, axis)) < kSquare) {
            face.lie_ = PullFace::Lie::ALONG;
        } else if (glm::length(glm::cross(support.normal_, axis)) < kSquare) {
            face.lie_         = PullFace::Lie::ACROSS;
            const auto caught = Overhang(*this, *index_, i, {origin, *d}, tolerance, size);
            if (!caught) {
                return {};
            }
            face.overhang_ = *caught;
        }

        /*
         * A plane's normal cone contributes one additional gamma(8) on
         * each side of the outward angle interval.
         */
        const auto n        = index_->normals_[i] / glm::length(index_->normals_[i]);
        const auto theta    = std::atan2(glm::length(glm::cross(n, ray)), glm::dot(n, ray));
        const auto g        = Detail::Gamma(8);
        face.normal_angles_ = {
            std::max(0., theta * (1. - g) - g - g),
            std::min(std::numbers::pi, theta * (1. + g) + g + g)};
    }
    return faces;
}

}
