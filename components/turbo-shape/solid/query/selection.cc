/**
 * @file selection.cc
 * @brief Measures selected faces and edges directly on a retained solid.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#include "body-query.h"
#include "face-index.h"
#include "planarity.h"

#include "solid/datum/points.h"
#include "solid/nurbs/homogeneous.h"
#include "solid/topo/edge-pick.h"

#include <cmath>
#include <glm/geometric.hpp>

namespace XOS::TS::Solid {

/**
 * @brief Combines incident face normals and falls back to a local probe near ambiguous ridges.
 * @param point Test point.
 * @param normal Direction from the negative to the positive side.
 * @return Material occupancy or no value for an unresolved boundary.
 */
std::optional<MaterialSides> BodyQuery::MaterialSidesAt(glm::dvec3 point, glm::dvec3 normal) const {
    const auto d = UnitDirection(normal);
    if (!d) {
        return {};
    }
    const auto location = Classify(point);
    if (!location) {
        return {};
    }
    if (location->location_ != PointClass::ON_BOUNDARY) {
        const bool inside = location->location_ == PointClass::INSIDE;
        return MaterialSides{inside, inside};
    }
    const double tol   = ZoneTolerance();
    const auto   faces = FacesAt(point, tol);
    if (!faces || faces->empty()) {
        return {};
    }
    bool positive = false, negative = false;
    for (const auto& hit : *faces) {
        const auto n = OutwardNormal(hit.second, point, tol);
        if (!n) {
            return {};
        }
        const auto dot = glm::dot(*d, *n);
        positive |= dot > 1.e-6;
        negative |= dot < -1.e-6;
    }
    if (positive != negative) {
        return MaterialSides{positive, negative};
    }
    /*
     * Take eight steps of two zone tolerances. Scaling by the body diagonal
     * would overshoot small details on otherwise large components.
     */
    const auto step = (16. * tol) * (*d);
    const auto a = Classify(point - step), b = Classify(point + step);
    if (!a || !b) {
        return {};
    }
    const auto enters = [&](PointClass c) {
        return c == PointClass::INSIDE || (!positive && !negative && c == PointClass::ON_BOUNDARY);
    };
    return MaterialSides{enters(a->location_), enters(b->location_)};
}

/**
 * @brief Resolves vertex before edge before face on each nearest visible crossing.
 * @param rays Source locations and directions in world coordinates.
 * @return Per-ray records retaining failure status without losing later results.
 */
std::vector<RayPick> BodyQuery::FireRays(std::span<const PickRay> rays) const {
    std::vector<RayPick> picks;
    picks.reserve(rays.size());
    KnownHits    hits;
    const double tol = ZoneTolerance();
    for (const auto& [origin, direction] : rays) {
        auto& pick = picks.emplace_back();
        if (!TraceRay(
                origin, direction, tol, std::numeric_limits<double>::infinity(), false, hits)) {
            continue;
        }
        pick.status_ = PickStatus::UNRESOLVED;
        if (hits.second) {
            continue;
        }
        if (hits.first.empty()) {
            pick.status_ = PickStatus::MISS;
            continue;
        }
        const auto& hit = hits.first.front();
        const auto  n   = OutwardNormal(hit.face_, hit.point_, tol);
        if (!n) {
            continue;
        }
        const auto& shell     = index_->body_.Shell();
        double      vertexGap = tol, edgeGap = tol;
        bool        complete = true;
        const auto  measure  = [&](std::span<const EdgeUse> uses) {
            for (const auto& use : uses) {
                const auto distance = glm::distance(shell.vertices_[use.vertex_], hit.point_);
                if (distance <= vertexGap) {
                    vertexGap    = distance;
                    pick.vertex_ = use.vertex_;
                }
            }
            if (pick.vertex_) {
                pick.edge_.reset();
                return;
            }
            for (const auto& use : uses) {
                const auto gap = EdgeDistance(use.edge_, hit.point_);
                if (!gap) {
                    complete = false;
                    return;
                }
                if (*gap <= edgeGap) {
                    edgeGap    = *gap;
                    pick.edge_ = use.edge_;
                }
            }
        };
        if (const auto* contour = index_->Contour(hit.face_)) {
            const auto uv = FaceUV(hit.face_, hit.point_, tol);
            if (!uv) {
                continue;
            }
            contour->VisitNear(shell, *uv, tol, measure);
        } else {
            measure(index_->body_.FaceEdges(hit.face_));
        }
        if (!complete) {
            pick.edge_.reset();
            continue;
        }
        pick.status_ = PickStatus::HIT;
        pick.hit_    = hit;
        pick.normal_ = *n;
    }
    return picks;
}

/**
 * @brief Projects within the specified trim or its outer boundary.
 * @param face Native face index.
 * @param point Input position.
 * @param tolerance Positive distance in model units.
 * @param outlineOnly Include the interior of holes in the projection domain.
 * @return Surface position or no result outside the tolerance band.
 */
std::optional<glm::dvec3> BodyQuery::PointOnFace(
    std::size_t face,
    glm::dvec3  point,
    double      tolerance,
    bool        outlineOnly) const noexcept {
    if (!index_ || face >= index_->normals_.size() || !index_->Exact(face) ||
        !Detail::Finite(point) || !(tolerance > 0. && std::isfinite(tolerance))) {
        return {};
    }
    const auto foot = index_->Foot(face, point, outlineOnly);
    if (!(glm::distance(point, foot) <= tolerance)) {
        return {};
    }
    if (const auto* plane = index_->Plane(face)) {
        const auto n = index_->normals_[face];
        return point - glm::dot(point - plane->origin_, n) * n;
    }
    return foot;
}

/**
 * @brief Measures the signed axial coordinate at the face centroid.
 * @param face Selected plane.
 * @param direction Measurement direction.
 * @param origin Reference position.
 * @return Level and tolerance, absent on tilt, invalid input or unknown trims.
 */
std::optional<glm::dvec2> BodyQuery::FaceSquareLevel(
    std::size_t face,
    glm::dvec3  direction,
    glm::dvec3  origin) const noexcept {
    const auto d = UnitDirection(direction);
    if (!d || !index_ || face >= index_->normals_.size() || !index_->Plane(face) ||
        !FacePlane(face) || !index_->Exact(face) || !Detail::Finite(origin) ||
        glm::length(glm::cross(index_->normals_[face], *d)) > 1.e-7) {
        return {};
    }

    glm::dvec3 center;
    if (index_->round_) {
        const auto& a = *index_->round_->outer_;
        center        = a.origin_ + (face ? a.height_ : 0.) * a.z_;
    } else {
        /*
         * Signed triangle areas account for holes and reentrant corners.
         * A nearby vertex keeps moment sums local after large translations.
         */
        const auto& shell = index_->body_.Shell();
        const auto  edges = index_->body_.FaceEdges(face);
        const auto  first = shell.vertices_[edges.front().vertex_];
        glm::dvec3  moment{};
        double      total = 0.;
        for (const auto& edge : edges) {
            const auto   a      = shell.vertices_[edge.vertex_] - first;
            const auto   b      = shell.vertices_[shell.uses_[edge.next_].vertex_] - first;
            const double weight = glm::dot(glm::cross(a, b), index_->normals_[face]);
            moment += weight * (a + b);
            total += weight;
        }
        if (total == 0.) {
            return {};
        }
        center = first + moment / (3. * total);
    }
    const double level = glm::dot(center - origin, *d);
    if (!std::isfinite(level)) {
        return {};
    }
    return glm::dvec2(level, ZoneTolerance());
}

/**
 * @brief Resolves edit picks against exact trims, breaking ties in native face order.
 * @param points Model-space picks inside the scale-dependent reach.
 * @return Distinct face ids in first-pick order or no value for an unresolved selection.
 */
std::optional<std::vector<std::size_t>> BodyQuery::PickFaces(
    std::span<const glm::dvec3> points) const {
    if (!index_ || points.empty()) {
        return {};
    }
    const auto                 count = index_->normals_.size();
    const double               reach = 2. * (index_->PickSize() * 1.e-3 + 1.e-6);
    std::vector<unsigned char> seen(count);
    std::vector<std::size_t>   picked;
    picked.reserve(std::min(points.size(), count));
    for (const auto p : points) {
        if (!Detail::Finite(p)) {
            return {};
        }
        std::size_t best       = count;
        double      limit      = reach;
        bool        unresolved = false;
        index_->Walk(
            [&](const auto& box) { return box.Near(p, limit); },
            [&](std::size_t face) {
                if (!index_->Exact(face)) {
                    unresolved = true;
                    return;
                }
                const double d = glm::distance(p, index_->Foot(face, p));
                if (!std::isfinite(d)) {
                    unresolved = true;
                } else if (d < limit || (d == limit && face < best)) {
                    best  = face;
                    limit = d;
                }
            });
        if (unresolved || best == count) {
            return {};
        }
        if (!seen[best]) {
            seen[best] = 1;
            picked.push_back(best);
        }
    }
    return picked;
}

/**
 * @brief Projects a point batch onto a single trimmed face.
 * @param face Native face index.
 * @param points Finite model-space locations.
 * @return Ordered distances or no result on an unresolved projection.
 */
std::optional<std::vector<double>> BodyQuery::FaceDistances(
    std::size_t                 face,
    std::span<const glm::dvec3> points) const {
    if (!index_ || face >= index_->normals_.size() || !index_->Exact(face)) {
        return {};
    }
    std::vector<double> out;
    out.reserve(points.size());
    for (const auto p : points) {
        const double distance = glm::distance(p, index_->Foot(face, p));
        if (!std::isfinite(distance)) {
            return {};
        }
        out.push_back(distance);
    }
    return out;
}

/**
 * @brief Searches the supplied face or edge selection in its original order.
 * @param point Finite model-space target.
 * @param faces Selected faces.
 * @param edges Selected edges.
 * @return Closest position and distance or no result when the selection cannot be measured.
 */
std::optional<std::pair<glm::dvec3, double>> BodyQuery::ClosestToPoint(
    glm::dvec3                   point,
    std::span<const std::size_t> faces,
    std::span<const std::size_t> edges) const {
    if (!index_ || !Detail::Finite(point) || faces.empty() == edges.empty()) {
        return {};
    }
    std::optional<std::pair<glm::dvec3, double>> best;
    for (const auto f : faces) {
        if (f >= index_->normals_.size()) {
            return {};
        }
        glm::dvec3 foot{};
        if (index_->Exact(f)) {
            foot = index_->Foot(f, point);
        } else if (const auto* sweep = index_->Sweep()) {
            const auto nearest = sweep->Foot(f, point);
            if (!nearest) {
                return {};
            }
            foot = *nearest;
        } else {
            return {};
        }
        const double distance = glm::distance(foot, point);
        if (!std::isfinite(distance)) {
            return {};
        }
        if (!best || distance < best->second) {
            best.emplace(foot, distance);
        }
    }
    for (const auto e : edges) {
        const auto hit = ClosestEdgePoint(index_->body_, e, point);
        if (!hit) {
            return {};
        }
        if (!best || hit->distance_ < best->second) {
            best.emplace(hit->point_, hit->distance_);
        }
    }
    return best;
}

/**
 * @brief Uses the existing planar support or verifies the complete tensor control hull.
 * @param face Native face index.
 * @return Outward unit frame or no value for a missing or nonplanar face.
 */
std::optional<PlaneForm> BodyQuery::FacePlane(std::size_t face) const noexcept {
    if (!index_ || face >= index_->normals_.size()) {
        return {};
    }
    if (const auto* plane = index_->Plane(face)) {
        const auto x = UnitDirection(plane->du_);
        if (!x) {
            return {};
        }
        return PlaneForm{plane->origin_, *x, glm::cross(index_->normals_[face], *x)};
    }
    const auto& g     = *index_->body_.Shell().geometry_;
    auto        frame = PlanarTensor(g.surfaces_[face]);
    if (frame && g.reversed_[face]) {
        frame->dv_ = -frame->dv_;
    }
    return frame;
}

/**
 * @brief Also admits a flat revolution through its exact tensor representation.
 * @param face Snapshot-local face index.
 * @return Oriented sketch placement or no value when no regular plane was proved.
 */
std::optional<PlaneForm> BodyQuery::SketchPlane(std::size_t face) const {
    const auto sense = FaceSense(face);
    if (!sense) {
        return {};
    }
    const auto& g = index_->body_.Shell().geometry_;
    if (!g || !std::get_if<Revolution>(g->surfaces_[face].Form())) {
        return FacePlane(face);
    }
    auto frame = PlanarTensor(g->surfaces_[face].ToNurbs());
    if (frame && !*sense) {
        frame->dv_ = -frame->dv_;
    }
    return frame;
}

/**
 * @brief Checks orientation against the original parametric support.
 * @param face Native face index.
 * @return Forward sense, absent for an invalid face.
 */
std::optional<bool> BodyQuery::FaceSense(std::size_t face) const noexcept {
    if (!index_ || face >= index_->normals_.size()) {
        return {};
    }
    const auto& g = index_->body_.Shell().geometry_;
    return !g || !g->reversed_[face];
}

/**
 * @brief Accesses a vertex without copying the retained topology.
 * @param vertex Native vertex index.
 * @return Position or no result for a missing vertex.
 */
std::optional<glm::dvec3> BodyQuery::VertexPoint(std::size_t vertex) const noexcept {
    if (!index_ || vertex >= index_->body_.Shell().vertices_.size()) {
        return {};
    }
    return index_->body_.Shell().vertices_[vertex];
}

/**
 * @brief Checks the native segment representation.
 * @param edge Native edge index.
 * @return True for a valid straight edge.
 */
bool BodyQuery::EdgeIsLine(std::size_t edge) const noexcept {
    if (!index_ || edge >= index_->body_.Shell().edges_.size()) {
        return false;
    }
    const auto& g = index_->body_.Shell().geometry_;
    return !g || !g->curves_[edge] || g->curves_[edge]->Controls().size() == 2;
}

}
