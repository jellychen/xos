/**
 * @file levels.cc
 * @brief Measures body and box levels without constructing a rotated copy.
 * @details Adapts SolidCraft measure and SMLib Brep transforms. See solid/NOTICE.
 */

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

#include "body-query.h"
#include "direction-plane.h"
#include "face-index.h"

#include "solid/affine/orthogonal.h"
#include "solid/nurbs/homogeneous.h"

#include <algorithm>
#include <cmath>

namespace XOS::TS::Solid {

namespace Detail {
using Point = glm::dvec3;

/**
 * @brief Builds the sketch axes used by SolidCraft Plane::from_normal.
 * @param origin Sketch origin.
 * @param direction Requested normal, normalized with the sketch length threshold.
 * @return Orthonormal sketch or no value on invalid input.
 */
std::optional<PlaneForm> DirectionPlane(Point origin, Point direction) noexcept {
    const auto normalize = [](Point& v) {
        const double length = glm::length(v);
        if (!(length > 1.e-9 && std::isfinite(length))) {
            return false;
        }
        v /= length;
        return true;
    };
    if (!Detail::Finite(origin) || !normalize(direction)) {
        return {};
    }

    /*
     * The sketch constructor normalizes both the proposed X direction and
     * the axes of the completed frame. These steps affect low-order bits.
     */
    Point x =
        std::abs(direction.z) > .9 ? Point(1., 0., 0.) : glm::cross(Point(0., 0., 1.), direction);
    x -= direction * glm::dot(x, direction);
    if (!normalize(x)) {
        return {};
    }
    Point y = glm::cross(direction, x);
    if (!normalize(x)) {
        return {};
    }
    Point normal = glm::cross(x, y);
    if (!normalize(normal)) {
        return {};
    }
    y = glm::cross(normal, x);
    if (!normalize(y)) {
        return {};
    }
    return PlaneForm{origin, x, y};
}
}

namespace {
using Point = glm::dvec3;
using Span  = std::optional<glm::dvec2>;

/**
 * @brief Applies the Z row of the native rigid transform and unions vertex bounds.
 * @param vertices Nonempty vertices of a polyhedron, borrowed during this call.
 * @param plane Reference frame before orthogonalization.
 * @return Tight Z limits or no value for a singular or nonfinite transform.
 */
Span TransformedLevels(std::span<const Point> vertices, const PlaneForm& plane) noexcept {
    /*
     * Transform::into_plane_frame forms a row-vector transform. SmBrep
     * then separates the three row lengths and builds an axis placement.
     */
    Point x = plane.du_;
    if (!Detail::Unitize(x)) {
        return {};
    }
    Point n = glm::cross(x, plane.dv_);
    if (!Detail::Unitize(n)) {
        return {};
    }
    const Point y = glm::cross(n, x);
    Point       u(x.x, y.x, n.x), v(x.y, y.y, n.y);
    const Point scale(glm::length(u), glm::length(v), glm::length(Point(x.z, y.z, n.z)));
    if (!(scale.x > 0. && scale.y > 0. && scale.z > 0.) || !Detail::Finite(scale)) {
        return {};
    }
    u /= scale.x;
    v /= scale.y;
    Point w = glm::cross(u, v);
    if (!Detail::Unitize(w)) {
        return {};
    }

    /*
     * A planar face needs only its boundary. Each line has its extrema at
     * its vertices. Keep scaling and translation in the native point order.
     */
    const double offset = -glm::dot(plane.origin_, n);
    glm::dvec2   levels(
        std::numeric_limits<double>::infinity(), -std::numeric_limits<double>::infinity());
    for (const Point p : vertices) {
        const Point  q = p * scale;
        const double z = offset + q.x * u.z + q.y * v.z + q.z * w.z;
        if (!std::isfinite(z)) {
            return {};
        }
        levels.x = std::min(levels.x, z);
        levels.y = std::max(levels.y, z);
    }
    return levels;
}
}

/**
 * @brief Measures the body in the plane frame, reusing the world box on axis normals.
 * @param plane Reference origin and independent axes.
 * @return Ordered signed distances, absent on unsupported geometry or invalid input.
 */
Span BodyQuery::LevelsAlong(const PlaneForm& plane) const noexcept {
    if (!index_ || !index_->polygon_bounds_ || !Detail::Finite(plane.origin_)) {
        return {};
    }

    /*
     * The kernel adapter treats near-coordinate normals as exact axes.
     * A negative normal reverses the two limits and the signs together.
     */
    Point      normal = glm::cross(plane.du_, plane.dv_);
    const auto length = glm::length(normal);
    if (length > 0. && std::isfinite(length)) {
        normal /= length;
        for (int i = 0; i < 3; ++i) {
            if (std::abs(std::abs(normal[i]) - 1.) > 1.e-12 ||
                std::abs(normal[(i + 1) % 3]) > 1.e-12 || std::abs(normal[(i + 2) % 3]) > 1.e-12) {
                continue;
            }
            const auto& [low, high] = *index_->polygon_bounds_;
            const double a = low[i] - plane.origin_[i], b = high[i] - plane.origin_[i];
            if (!std::isfinite(a) || !std::isfinite(b)) {
                return {};
            }
            /*
             * Translation precedes the signed coordinate in TransformPoint.
             * Subtract in this order to retain positive zero at coincidence.
             */
            return normal[i] > 0.
                       ? glm::dvec2(a, b)
                       : glm::dvec2(plane.origin_[i] - high[i], plane.origin_[i] - low[i]);
        }
    }
    return TransformedLevels(index_->body_.Shell().vertices_, plane);
}

/**
 * @brief Uses the sketch normal constructor before measuring a directional span.
 * @param origin Finite world origin.
 * @param direction Proposed normal.
 * @return Signed limits or no value for an unsupported body or direction.
 */
Span BodyQuery::LevelsAlongDirection(Point origin, Point direction) const noexcept {
    const auto plane = Detail::DirectionPlane(origin, direction);
    return plane ? LevelsAlong(*plane) : Span{};
}

/**
 * @brief Accumulates the heights of the world-box corners in native mask order.
 * @param plane Sketch frame with unit axes.
 * @return Corner heights or no value for an unsupported body or invalid plane.
 */
Span BodyQuery::BoxLevels(const PlaneForm& plane) const noexcept {
    const Point n = glm::cross(plane.du_, plane.dv_);
    if (!index_ || !index_->polygon_bounds_ || !Detail::Finite(plane.origin_) ||
        !Detail::Finite(n) || !(glm::dot(n, n) > 0.)) {
        return {};
    }
    const auto& box = *index_->polygon_bounds_;
    glm::dvec2  levels(
        std::numeric_limits<double>::infinity(), -std::numeric_limits<double>::infinity());
    for (unsigned mask = 0; mask < 8; ++mask) {
        const Point  corner(box[mask & 1].x, box[(mask >> 1) & 1].y, box[mask >> 2].z);
        const double z = glm::dot(corner - plane.origin_, n);
        if (!std::isfinite(z)) {
            return {};
        }
        levels.x = std::min(levels.x, z);
        levels.y = std::max(levels.y, z);
    }
    return levels;
}

/**
 * @brief Resolves the box rejection and vertex witnesses before a frame transform.
 * @param plane Reference sketch.
 * @param tolerance Strict signed cutoff.
 * @return Decision or no value when the query cannot be resolved.
 */
std::optional<bool> BodyQuery::ReachesPastPlane(const PlaneForm& plane, double tolerance)
    const noexcept {
    const auto box = BoxLevels(plane);
    if (!box || !std::isfinite(tolerance)) {
        return {};
    }
    if (box->y <= tolerance) {
        return false;
    }
    const Point normal = glm::cross(plane.du_, plane.dv_);
    for (const auto p : index_->body_.Shell().vertices_) {
        if (glm::dot(p - plane.origin_, normal) > tolerance) {
            return true;
        }
    }
    const auto levels = LevelsAlong(plane);
    if (!levels) {
        return {};
    }
    return levels->y > tolerance;
}

/**
 * @brief Computes a section overhang using the native perpendicular axis pair.
 * @param end Finite endpoint of the section.
 * @param toward Direction of extension.
 * @return Positive reach, zero behind the end, or no value for an invalid query.
 */
std::optional<double> BodyQuery::ReachPast(Point end, Point toward) const noexcept {
    Point x(0.), y;
    if (!index_ || !index_->polygon_bounds_ || !Detail::Finite(end) ||
        !Detail::OrthogonalFrame(toward, x, y)) {
        return {};
    }
    const auto levels = TransformedLevels(index_->body_.Shell().vertices_, {end, x, y});
    if (!levels) {
        return {};
    }
    return std::max(levels->y, 0.);
}

}
