/**
 * @file body-query.cc
 * @brief Resolves trim membership and oriented normals on indexed faces.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#include "body-query.h"

#include "face-index.h"

#include "solid/nurbs/homogeneous.h"
#include "solid/surface/cylinder.h"

#include <algorithm>
#include <cmath>
#include <glm/geometric.hpp>

namespace XOS::TS::Solid {

/**
 * @brief Resolves a chart and bounds once for a series of local projections.
 * @param face Native face index.
 * @return A retained query or no value for unsupported face domains.
 */
std::optional<FaceProjection> BodyQuery::PrepareProjection(std::size_t face) const {
    const auto bounds = UVBounds(face);
    return bounds ? FaceProjection::Create(FaceSurface(face), *bounds) : std::nullopt;
}

/**
 * @brief Projects a point within the face parameter box.
 * @param face Native face index.
 * @param point World-space query.
 * @param guess Optional initial parameters in the face chart.
 * @return Local answer or failure status.
 */
SurfacePoint BodyQuery::FaceSurfaceClosest(
    std::size_t               face,
    glm::dvec3                point,
    std::optional<glm::dvec2> guess) const {
    const auto projection = PrepareProjection(face);
    return projection ? projection->Closest(point, guess) : SurfacePoint{};
}

/**
 * @brief Projects from the chart center, preserving failed slots in source order.
 * @param face Native face index.
 * @param points Requests in model units.
 * @return Optional positions or an absent batch for an unavailable chart.
 */
std::optional<std::vector<std::optional<glm::dvec3>>> BodyQuery::FaceSurfacePoints(
    std::size_t                 face,
    std::span<const glm::dvec3> points) const {
    const auto projection = PrepareProjection(face);
    if (!projection) {
        return {};
    }
    std::vector<std::optional<glm::dvec3>> positions(points.size());
    if (!projection->Points(points, positions)) {
        return {};
    }
    return positions;
}

/**
 * @brief Tests intrinsic chart reversal without applying the topological face sense.
 * @param face Native face index.
 * @return Label reversal or no value when unknown.
 */
std::optional<bool> BodyQuery::FaceFormTurns(std::size_t face) const noexcept {
    if (!index_ || face >= index_->normals_.size()) {
        return {};
    }
    if (index_->Plane(face)) {
        return false;
    }
    const auto exact = index_->body_.ExactFace(face);
    return exact ? exact->FormTurns() : std::nullopt;
}

namespace {

using Point = glm::dvec3;

/**
 * @brief Validates distance and point inputs before traversing any boxes.
 * @param point Model position.
 * @param accept Maximum accepted distance.
 * @return True for finite data and nonnegative slack.
 */
bool Valid(Point point, double accept) noexcept {
    return Detail::Finite(point) && std::isfinite(accept) && accept >= 0.;
}

/**
 * @brief Inverts the basis of a planar face, including scaled prism walls.
 * @param frame Native parameter frame.
 * @param point Location relative to the frame origin.
 * @return Coordinates on the support.
 */
glm::dvec2 UV(const PlaneForm& frame, Point point) noexcept {
    const auto n = glm::cross(frame.du_, frame.dv_);
    return glm::dvec2(
               glm::dot(glm::cross(point, frame.dv_), n),
               glm::dot(glm::cross(frame.du_, point), n)) /
           glm::dot(n, n);
}

/**
 * @brief Clamps a meridional projection to a disk, annulus or bounded round wall.
 * @param profile Recognized pair of concentric supports.
 * @param face Face number in the split round body.
 * @param point World location.
 * @param outlineOnly Ignore the bore of an annular cap.
 * @param periodic True for a complete wall without half-turn restrictions.
 * @return Nearest point on this bounded face in model coordinates.
 */
Point RoundFoot(
    const Detail::RoundProfile& profile,
    std::size_t                 face,
    Point                       point,
    bool                        outlineOnly,
    bool                        periodic) noexcept {
    const auto&  a     = face >= 4 ? *profile.inner_ : *profile.outer_;
    const auto   delta = point - a.origin_, yAxis = glm::cross(a.z_, a.x_);
    const double x = glm::dot(delta, a.x_), y = glm::dot(delta, yAxis), z = glm::dot(delta, a.z_);
    const double rho    = std::hypot(x, y);
    Point        radial = rho > 0. ? (x * a.x_ + y * yAxis) / rho : a.x_;
    if (face < 2) {
        const double outer = face ? a.end_radius_ : a.radius_,
                     inner = !outlineOnly && profile.inner_ ? profile.inner_->radius_ : 0.;
        return a.origin_ + (face ? a.height_ : 0.) * a.z_ + std::clamp(rho, inner, outer) * radial;
    }
    /*
     * Outside this half turn the nearest azimuth is one of its seam rails.
     * Project onto the corresponding straight generator before clamping height.
     */
    const bool outside = !periodic && (face % 2 ? y > 0. : y < 0.);
    if (outside) {
        radial = std::copysign(1., x) * a.x_;
    }
    const double slope = (a.end_radius_ - a.radius_) / a.height_;
    const double h     = std::clamp(
        (z + slope * ((outside ? std::abs(x) : rho) - a.radius_)) / (1. + slope * slope),
        0.,
        a.height_);
    return a.origin_ + h * a.z_ + (a.radius_ + slope * h) * radial;
}

}

/**
 * @brief Finds a foot on the bounded face, including edges and hole boundaries.
 * @param face Valid face number with an exact trim test.
 * @param point Finite world position.
 * @param outlineOnly Include only the exterior trim loop.
 * @return Closest point on the closure of the face.
 */
glm::dvec3 Detail::FaceIndex::Foot(std::size_t face, glm::dvec3 point, bool outlineOnly)
    const noexcept {
    if (round_) {
        return RoundFoot(*round_, RoundSlot(face), point, outlineOnly, PeriodicRound());
    }
    const auto& shell     = body_.Shell();
    const auto& frame     = *Plane(face);
    const auto  uv        = UV(frame, point - frame.origin_);
    const auto  n         = normals_[face];
    const auto  projected = point - n * glm::dot(point - frame.origin_, n);
    Point       nearest   = projected;
    double      best      = std::numeric_limits<double>::infinity();
    bool        inside    = false;
    /*
     * A half-open crossing rule counts a vertex only once. Nearest distances
     * use world coordinates because U and V can have different scales.
     */
    auto edges = body_.FaceEdges(face);
    if (outlineOnly) {
        edges = edges.first(body_.FaceLoops(face).front().size_);
    }
    for (const auto& use : edges) {
        const auto& next = shell.uses_[use.next_];
        const auto  u = use.uv_, v = next.uv_;
        if ((u.y > uv.y) != (v.y > uv.y)) {
            inside ^= uv.x < u.x + (v.x - u.x) * ((uv.y - u.y) / (v.y - u.y));
        }
        const auto   a = shell.vertices_[use.vertex_], d = shell.vertices_[next.vertex_] - a;
        const double t = std::clamp(glm::dot(point - a, d) / glm::dot(d, d), 0., 1.);
        const auto   p = a + t * d, delta = p - point;
        const double squared = glm::dot(delta, delta);
        if (squared < best) {
            best    = squared;
            nearest = p;
        }
    }
    return inside ? projected : nearest;
}

/**
 * @brief Retains the original body and builds immutable acceleration data.
 * @param body Snapshot to query.
 */
BodyQuery::BodyQuery(const Body& body) {
    if (body) {
        index_ = std::make_shared<const Detail::FaceIndex>(body);
    }
}

/**
 * @brief Reads the body without copying geometry or changing history.
 * @return Shared immutable snapshot.
 */
Body BodyQuery::Snapshot() const noexcept {
    return index_ ? index_->body_ : Body{};
}

/**
 * @brief Reads the native support independently of its trims.
 * @param face Face index in the snapshot.
 * @return Shared surface or an invalid handle for a missing face.
 */
Surface BodyQuery::FaceSurface(std::size_t face) const {
    if (!index_) {
        return {};
    }
    const auto& shell = index_->body_.Shell();
    if (face >= shell.faces_.size()) {
        return {};
    }
    return shell.geometry_ ? shell.geometry_->surfaces_[face]
                           : Surface::Plane(shell.faces_[face].plane_);
}

/**
 * @brief Projects onto the supporting surface before testing the trims.
 * @param face Face index in the snapshot.
 * @param point Finite world position.
 * @param accept Nonnegative distance tolerance in model units.
 * @return Native parameters within the distance limit, otherwise no value.
 */
std::optional<glm::dvec2> BodyQuery::FaceUV(std::size_t face, glm::dvec3 point, double accept)
    const noexcept {
    if (!index_ || !Valid(point, accept) || face >= index_->normals_.size()) {
        return {};
    }
    if (const auto* plane = index_->Plane(face)) {
        const auto d = point - plane->origin_;
        if (std::abs(glm::dot(d, index_->normals_[face])) > accept) {
            return {};
        }
        const auto uv = UV(*plane, d);
        if (std::isfinite(uv.x) && std::isfinite(uv.y)) {
            return uv;
        }
        return {};
    }
    if (!index_->round_) {
        return index_->projectors_[face]->Project(point, accept);
    }
    const auto foot = index_->Foot(face, point);
    if (!(glm::distance(point, foot) <= accept)) {
        return {};
    }
    const auto& wall = *index_->round_->outer_;
    const auto  u =
        Detail::RimParameter({wall.origin_, wall.x_, glm::cross(wall.z_, wall.x_)}, foot);
    if (!u) {
        return {};
    }
    const auto z = std::clamp(glm::dot(foot - wall.origin_, wall.z_), 0., wall.height_);
    return glm::dvec2(index_->RoundSlot(face) % 2 && *u == 0. ? 4. : *u, z);
}

/**
 * @brief Reads the outward unit normal in the sense of the shell.
 * @param face Face index in the snapshot.
 * @param uv Native surface parameters.
 * @return Oriented normal or no value at a singular or absent face.
 */
std::optional<glm::dvec3> BodyQuery::FaceNormal(std::size_t face, glm::dvec2 uv) const noexcept {
    if (!index_ || face >= index_->normals_.size() || !std::isfinite(uv.x) ||
        !std::isfinite(uv.y)) {
        return {};
    }
    if (index_->Plane(face)) {
        return index_->normals_[face];
    }
    const auto& g   = *index_->body_.Shell().geometry_;
    const auto  jet = g.surfaces_[face].Jet(uv.x, uv.y, 1);
    if (!jet) {
        return {};
    }
    auto n = jet->Normal();
    if (n && g.reversed_[face]) {
        *n = -*n;
    }
    return n;
}

/**
 * @brief Tests the bounded face including all hole boundaries.
 * @param face Face index in the snapshot.
 * @param point Finite world position.
 * @param accept Nonnegative distance tolerance in model units.
 * @return Membership or no value for an invalid or unresolved trim.
 */
std::optional<bool> BodyQuery::Contains(std::size_t face, glm::dvec3 point, double accept)
    const noexcept {
    if (!index_ || !Valid(point, accept) || face >= index_->normals_.size() ||
        !index_->Exact(face)) {
        return {};
    }
    if (const auto* p = index_->Plane(face)) {
        if (std::abs(glm::dot(point - p->origin_, index_->normals_[face])) > accept) {
            return false;
        }
        if (!index_->contours_.empty()) {
            if (const auto* contour = index_->Contour(face)) {
                return contour->Contains(
                    index_->body_.Shell(), UV(*p, point - p->origin_), point, accept);
            }
        }
    }
    const auto foot = index_->Foot(face, point);
    if (!Detail::Finite(foot)) {
        return {};
    }
    return glm::distance(point, foot) <= accept;
}

/**
 * @brief Evaluates an oriented normal only on the trimmed face.
 * @param face Face index in the snapshot.
 * @param point Finite world position.
 * @param accept Nonnegative distance tolerance in model units.
 * @return Unit normal or no value outside the face.
 */
std::optional<glm::dvec3>
BodyQuery::OutwardNormal(std::size_t face, glm::dvec3 point, double accept) const noexcept {
    if (index_ && face < index_->normals_.size() && !index_->Exact(face) && !index_->Plane(face) &&
        UVBounds(face)) {
        const auto uv = FaceUV(face, point, accept);
        return uv ? FaceNormal(face, *uv) : std::nullopt;
    }
    if (Contains(face, point, accept) != true) {
        return {};
    }
    const auto uv = FaceUV(face, point, accept);
    return uv ? FaceNormal(face, *uv) : std::nullopt;
}

/**
 * @brief Collects every trimmed face containing the location.
 * @param point Finite world position.
 * @param accept Nonnegative distance tolerance in model units.
 * @return Distance and face pairs sorted by distance then index, absent if incomplete.
 */
std::optional<std::vector<std::pair<double, std::size_t>>> BodyQuery::FacesAt(
    glm::dvec3 point,
    double     accept) const {
    if (!index_ || !Valid(point, accept)) {
        return {};
    }
    std::vector<std::pair<double, std::size_t>> hits;
    bool                                        complete = true;
    index_->Walk(
        [&](const auto& box) { return box.Near(point, accept); },
        [&](std::size_t face) {
            if (!index_->Exact(face)) {
                complete = false;
                return;
            }
            const auto d = glm::distance(index_->Foot(face, point), point);
            if (!std::isfinite(d)) {
                complete = false;
                return;
            }
            if (d <= accept) {
                hits.emplace_back(d, face);
            }
        });
    if (!complete) {
        return {};
    }
    std::sort(hits.begin(), hits.end());
    return hits;
}

/**
 * @brief Accumulates signed face votes against a set of directed samples.
 * @param normal Reference normal.
 * @param samples World locations and tangent directions.
 * @param accept Nonnegative distance tolerance in model units.
 * @return Faces with a negative vote in record order or no value on failure.
 */
std::optional<std::vector<std::size_t>> BodyQuery::FacesAgainst(
    glm::dvec3                                         normal,
    std::span<const std::pair<glm::dvec3, glm::dvec3>> samples,
    double                                             accept) const {
    if (!index_ || !Valid(normal, accept)) {
        return {};
    }
    std::vector<double> votes(index_->normals_.size());
    for (const auto& [p, d] : samples) {
        const auto   cross  = glm::cross(d, normal);
        const double length = glm::length(cross);
        if (!Detail::Finite(p) || !std::isfinite(length)) {
            return {};
        }
        if (length == 0.) {
            continue;
        }
        const auto hits = FacesAt(p, accept);
        if (!hits) {
            return {};
        }
        for (const auto& hit : *hits) {
            const auto n = OutwardNormal(hit.second, p, accept);
            if (!n) {
                return {};
            }
            votes[hit.second] += glm::dot(*n, cross / length);
        }
    }
    std::vector<std::size_t> result;
    for (std::size_t f = 0; f < votes.size(); ++f) {
        if (votes[f] < 0.) {
            result.push_back(f);
        }
    }
    return result;
}

}
