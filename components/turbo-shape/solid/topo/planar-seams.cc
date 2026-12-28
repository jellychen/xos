/**
 * @file planar-seams.cc
 * @brief Checks local glue radii and chooses the surviving straight edge.
 * @details Adapted from NVIDIA SMLib and SolidCore. See solid/NOTICE.
 */

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

#include "planar-seams.h"
#include "boundary.h"
#include "seam-probe.h"
#include "solid/curve/plane-section.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <numbers>
#include <optional>
#include <glm/common.hpp>
#include <glm/geometric.hpp>

namespace XOS::TS::Solid::Detail {

namespace {
using Point = glm::dvec3;

/**
 * @brief Measures the maximum distance of a segment to a bounded planar chart.
 * @param shell Checked incidence.
 * @param use Use on the opposite face.
 * @param a First line endpoint.
 * @param b Second line endpoint.
 * @return Maximum endpoint distance to the rectangular parameter domain.
 */
double Drop(const Boundary& shell, std::uint32_t use, Point a, Point b) noexcept {
    const auto& face  = shell.faces_[shell.loops_[shell.uses_[use].loop_].face_];
    const auto& plane = face.plane_;
    const auto& outer = shell.loops_[face.first_];
    auto        low = shell.uses_[outer.first_].uv_, high = low;
    for (std::uint32_t i = 1; i < outer.size_; ++i) {
        const auto uv = shell.uses_[outer.first_ + i].uv_;
        low           = glm::min(low, uv);
        high          = glm::max(high, uv);
    }
    /*
     * Opposing coordinate planes share the same increasing support axes.
     * Their outward trim frames can start at the opposite end of a wall.
     */
    auto origin = plane.origin_;
    for (int axis = 0; axis < 2; ++axis) {
        const auto direction = axis ? plane.dv_ : plane.du_;
        if (high[axis] > 0. && (direction.x == -1. || direction.y == -1. || direction.z == -1.)) {
            origin += direction * high[axis];
            low[axis] -= high[axis];
            high[axis] = 0.;
        }
    }
    double gap = 0.;
    for (auto p : {a, b}) {
        const auto d = p - origin;
        const auto uv =
            glm::clamp(glm::dvec2(glm::dot(d, plane.du_), glm::dot(d, plane.dv_)), low, high);
        gap = std::max(gap, glm::distance(p, origin + uv.x * plane.du_ + uv.y * plane.dv_));
    }
    return gap;
}
}

/**
 * @brief Converts native line parameters in the same order as a trimmed source line.
 * @param direction Vector from the requested start to end.
 * @param fraction Relative position in the requested direction.
 * @return Point on the original analytic line.
 */
glm::dvec3 SeamLine::Point(glm::dvec3 direction, double fraction) const noexcept {
    const bool   reverse = glm::dot(direction, axis_) < 0.;
    const double t       = reverse ? (1. - fraction) * native_.y + fraction * native_.x
                                   : (1. - fraction) * native_.x + fraction * native_.y;
    return At(t);
}

/**
 * @brief Retrieves the retained interval by surviving halfedge.
 * @param edge Twin directed uses.
 * @return Borrowed line or null for an untrimmed edge.
 */
const SeamLine* PlanarSeams::Span(glm::uvec2 edge) const noexcept {
    if (lines_.empty() || edge.x >= primary_.size() || edge.y >= primary_.size()) {
        return nullptr;
    }
    const auto id = primary_[edge.x] ? edge.x : edge.y;
    const auto it = std::ranges::lower_bound(lines_, id, {}, &decltype(lines_)::value_type::first);
    return it != lines_.end() && it->first == id ? &it->second : nullptr;
}

/**
 * @brief Looks up a source coordinate that cannot be recovered by projection.
 * @param use Directed corner index.
 * @param projected Unit-frame projection of the world point.
 * @return Original parameter or its exact projection.
 */
glm::dvec2 PlanarSeams::Parameter(std::size_t use, glm::dvec2 projected) const noexcept {
    if (parameters_.empty()) {
        return projected;
    }
    const auto it =
        std::ranges::lower_bound(parameters_, use, {}, &decltype(parameters_)::value_type::first);
    return it != parameters_.end() && it->first == use ? it->second : projected;
}

/**
 * @brief Tests that every original trim endpoint is inside its recorded vertex zone.
 * @param shell Checked closed incidence.
 * @return False for stale, nonfinite or incompatible records.
 */
bool PlanarSeams::Matches(const Boundary& shell) const noexcept {
    if (shell.geometry_) {
        return false;
    }
    if (corners_.empty()) {
        return radii_.empty();
    }
    if (corners_.size() != shell.uses_.size() || radii_.size() != shell.vertices_.size()) {
        return false;
    }
    if (!primary_.empty() && primary_.size() != corners_.size()) {
        return false;
    }
    for (std::size_t i = 0; i < corners_.size(); ++i) {
        const auto& use = shell.uses_[i];
        if (use.vertex_ >= radii_.size() || use.loop_ >= shell.loops_.size()) {
            return false;
        }
        const auto f = shell.loops_[use.loop_].face_;
        if (f >= shell.faces_.size()) {
            return false;
        }
        const auto&      plane  = shell.faces_[f].plane_;
        const double     radius = radii_[use.vertex_];
        const auto       corner = corners_[i];
        const auto       d      = corner - plane.origin_;
        const glm::dvec2 uv(glm::dot(d, plane.du_), glm::dot(d, plane.dv_));
        if (!(radius > 0. && radius <= 1. &&
              glm::distance(corner, shell.vertices_[use.vertex_]) <= radius &&
              Parameter(i, uv) == use.uv_)) {
            return false;
        }
    }
    /* Every paired line must have exactly one surviving use. */
    for (const auto edge : shell.edges_) {
        if (!primary_.empty() && primary_[edge.x] == primary_[edge.y]) {
            return false;
        }
    }
    return true;
}

/**
 * @brief Chooses the line that better fits its neighboring planar domain.
 * @param shell Checked planar incidence.
 * @param edge Paired use indices.
 * @param priority Order in the merged vertex's incident list.
 * @return True if the primary use provides the retained line.
 */
static bool KeepFirst(
    const Boundary&                shell,
    glm::uvec2                     edge,
    std::span<const std::uint64_t> priority) noexcept {
    const auto  corners = shell.seams_->Corners();
    const auto& x       = shell.uses_[edge.x];
    const auto& y       = shell.uses_[edge.y];

    const auto p = corners[edge.x], q = corners[x.next_], r = corners[y.next_], s = corners[edge.y];

    /* For a linear edge the maximum separation is attained at an endpoint. */
    if (p != r || q != s) {
        const double left = Drop(shell, edge.y, p, q), right = Drop(shell, edge.x, r, s);
        if (left != right) {
            return left < right;
        }
    }
    /*
     * Equal-valence straight curves have equal knot counts. The first
     * surviving vertex visits its original edges before appended incidences.
     */
    return x.vertex_ < y.vertex_ ? priority[edge.x] <= priority[y.next_]
                                 : priority[x.next_] <= priority[edge.y];
}

/**
 * @brief Tests a planar material patch using the even-odd rule on every trim.
 * @param shell Checked shell.
 * @param face Oriented planar face.
 * @param p Candidate in space.
 * @return True for a point inside the bounded support.
 */
static bool Inside(const Boundary& shell, const Face& face, Point p) noexcept {
    const auto&      frame = face.plane_;
    const auto       d     = p - frame.origin_;
    const glm::dvec2 uv(glm::dot(d, frame.du_), glm::dot(d, frame.dv_));
    bool             inside = false;
    for (std::uint32_t j = 0; j < face.size_; ++j) {
        const auto& loop = shell.loops_[face.first_ + j];
        auto        a    = shell.uses_[loop.first_ + loop.size_ - 1].uv_;
        for (std::uint32_t k = 0; k < loop.size_; ++k) {
            const auto b = shell.uses_[loop.first_ + k].uv_;
            if ((a.y > uv.y) != (b.y > uv.y) &&
                uv.x < a.x + (b.x - a.x) * ((uv.y - a.y) / (b.y - a.y))) {
                inside = !inside;
            }
            a = b;
        }
    }
    return inside;
}

/**
 * @brief Checks that the exterior ray reaches its selected edge before an unrelated face.
 * @param shell Checked planar incidence.
 * @param edge Paired use indices.
 * @param origin Exterior ray origin.
 * @param target Selected point on the spatial line.
 * @return False if a different patch hides the selected edge.
 */
static bool Visible(const Boundary& shell, glm::uvec2 edge, Point origin, Point target) noexcept {
    const auto direction = target - origin;
    const auto first     = shell.loops_[shell.uses_[edge.x].loop_].face_;
    const auto second    = shell.loops_[shell.uses_[edge.y].loop_].face_;
    for (std::uint32_t i = 0; i < shell.faces_.size(); ++i) {
        if (i == first || i == second) {
            continue;
        }
        const auto& face   = shell.faces_[i];
        const auto& plane  = face.plane_;
        const auto  normal = glm::cross(plane.du_, plane.dv_);
        const auto  slope  = glm::dot(direction, normal);
        if (slope == 0.) {
            continue;
        }
        const double t = glm::dot(plane.origin_ - origin, normal) / slope;
        if (t > 0. && t < 1. && Inside(shell, face, origin + t * direction)) {
            return false;
        }
    }
    return true;
}

/**
 * @brief Selects one incident line in native edge direction.
 * @param shell Checked planar incidence.
 * @param edge Paired use indices.
 * @return First and last point on the retained spatial line.
 */
std::array<Point, 2> PlanarSeams::Line(const Boundary& shell, glm::uvec2 edge) const noexcept {
    const auto& x = shell.uses_[edge.x];
    const auto& y = shell.uses_[edge.y];
    if (corners_.empty()) {
        return {shell.vertices_[x.vertex_], shell.vertices_[y.vertex_]};
    }
    if (primary_[edge.x]) {
        return {corners_[edge.x], corners_[x.next_]};
    }
    return {corners_[y.next_], corners_[edge.y]};
}

/**
 * @brief Returns the zone after the shell and full boundary exterior probes.
 * @param edge Paired use indices.
 * @return Edge tolerance in model units.
 */
double PlanarSeams::EdgeZone(glm::uvec2 edge) const noexcept {
    const auto key = std::min(edge.x, edge.y);
    const auto it  = std::lower_bound(zones_.begin(), zones_.end(), std::pair{key, 0.});
    return it != zones_.end() && it->first == key ? it->second : ZoneTolerance();
}

/**
 * @brief Measures a straight trim's plane residual before changing incidence.
 * @param shell Source shell.
 * @param id Directed use of the retained spatial line.
 * @return Twice its maximum absolute normal displacement.
 */
double PlanarSeams::ProjectionRadius(const Boundary& shell, std::uint32_t id) const noexcept {
    const auto& trim   = shell.uses_[id];
    const auto  edge   = shell.edges_[trim.edge_];
    const auto [a, b]  = Line(shell, edge);
    const auto& plane  = shell.faces_[shell.loops_[trim.loop_].face_].plane_;
    const auto  normal = glm::cross(plane.du_, plane.dv_);
    return 2. * std::max(
                    std::abs(glm::dot(a - plane.origin_, normal)),
                    std::abs(glm::dot(b - plane.origin_, normal)));
}

/**
 * @brief Updates a spatial line's radius when a UV trim is materialized.
 * @param shell Checked incidence.
 * @param id Directed trim to materialize.
 */
void PlanarSeams::Project(const Boundary& shell, std::uint32_t id) {
    const auto   edge   = shell.edges_[shell.uses_[id].edge_];
    const double radius = ProjectionRadius(shell, id);
    if (!(radius > ZoneTolerance())) {
        return;
    }
    zones_.emplace_back(std::min(edge.x, edge.y), radius);
    for (auto use : {edge.x, edge.y}) {
        auto& vertex = radii_[shell.uses_[use].vertex_];
        vertex       = std::max(vertex, radius);
    }
}

/**
 * @brief Visits bounded face domains used for point classification along the exterior ray.
 * @param shell Sewn boundary.
 * @param probe Ray selected by the exterior region search.
 * @return First intervening face, or UINT32_MAX for an edge hit.
 */
std::uint32_t PlanarSeams::Trace(const Boundary& shell, const SeamProbe& probe) {
    const auto    origin    = probe.origin_;
    const auto    direction = probe.Direction();
    const auto    length    = glm::distance(probe.target_, origin);
    const auto    edge      = probe.edge_;
    const auto    a         = shell.loops_[shell.uses_[edge.x].loop_].face_;
    const auto    b         = shell.loops_[shell.uses_[edge.y].loop_].face_;
    double        firstHit  = length - 2. * ZoneTolerance();
    double        wall      = std::numeric_limits<double>::infinity();
    std::uint32_t other     = UINT32_MAX;
    std::uint32_t index     = UINT32_MAX;
    for (std::uint32_t i = 0; i < shell.faces_.size(); ++i) {
        const auto&  face   = shell.faces_[i];
        const auto&  plane  = face.plane_;
        const auto   normal = glm::cross(plane.du_, plane.dv_);
        const double slope  = glm::dot(normal, direction);
        if (slope == 0.) {
            continue;
        }
        const double t = glm::dot(plane.origin_ - origin, normal) / slope;
        if (t < 0.) {
            continue;
        }
        const auto hit   = origin + t * direction;
        const auto first = shell.loops_[face.first_].first_;
        if (!(Drop(shell, first, hit, hit) <= 2. * ZoneTolerance())) {
            continue;
        }
        if ((i == a || i == b) && std::abs(t - length) < ZoneTolerance()) {
            wall  = t;
            other = i;
        }
        if (t < firstHit) {
            firstHit = t;
            index    = i;
        }
        for (std::uint32_t h = 0; h < face.size_; ++h) {
            const auto& loop = shell.loops_[face.first_ + h];
            for (std::uint32_t j = 0; j < loop.size_; ++j) {
                Project(shell, loop.first_ + j);
            }
        }
    }
    /*
     * SmGlobalSolver keeps the end hits within their combined zones.
     * When the nearer plane builds a trim, the edge zone can grow before
     * this test. A previously visited wall at the same depth can instead
     * occupy the end of the sorted list.
     */
    if (index != UINT32_MAX && (index == a || index == b) && other != UINT32_MAX) {
        const auto&  plane  = shell.faces_[index].plane_;
        const auto   normal = glm::cross(plane.du_, plane.dv_);
        const auto   line   = Line(shell, edge);
        const double zone   = 2. * std::max(
                                     std::abs(glm::dot(line[0] - plane.origin_, normal)),
                                     std::abs(glm::dot(line[1] - plane.origin_, normal)));
        if (length - firstHit <= ZoneTolerance() + zone) {
            const double depth      = probe.Distance(shell, direction);
            const auto   center     = probe.bounds_[0] + .5 * (probe.bounds_[1] - probe.bounds_[0]);
            const double scaledZero = 1.e-4 * (1. + glm::distance(probe.bounds_[1], center));
            if (depth - firstHit < scaledZero &&
                (depth > wall || probe.Before(shell, index, other)) &&
                depth - firstHit <= ZoneTolerance() + zone) {
                return UINT32_MAX;
            }
        }
    }
    return index;
}

/**
 * @brief Classifies an exterior ray against the original pair of planar binormals.
 * @param shell Verified oriented shell.
 * @param edge Adjacent face uses of the selected exterior edge.
 * @param turned Differences between the input and the outward face walks.
 * @param ray Vector from the edge to the external probe.
 * @return Whether the probe is outside, or no result if the binormal step leaves the domain.
 */
static std::optional<bool> Sector(
    const Boundary&                shell,
    glm::uvec2                     edge,
    std::span<const unsigned char> turned,
    Point                          ray) noexcept {
    const auto& x = shell.uses_[edge.x];
    const auto& y = shell.uses_[edge.y];
    const auto  a = shell.loops_[x.loop_].face_, b = shell.loops_[y.loop_].face_;
    if (!turned[a] && !turned[b]) {
        return false;
    }

    /*
     * Work in the transverse plane. The sector runs from the first
     * inward binormal to its radial mate around the directed tangent.
     */
    const auto  line    = shell.seams_->Line(shell, edge);
    const auto  tangent = glm::normalize(line[1] - line[0]);
    const auto& left    = shell.faces_[a].plane_;
    const auto& right   = shell.faces_[b].plane_;
    const auto  start = glm::cross(glm::cross(left.du_, left.dv_), turned[a] ? -tangent : tangent);
    const auto  end = glm::cross(glm::cross(right.du_, right.dv_), turned[b] ? tangent : -tangent);
    /*
     * Near a sector boundary the reference samples both binormals
     * away from the edge. On a plane their directions are constant,
     * but a reversed use can move beyond the finite support.
     */
    const auto   transverse = glm::cross(glm::cross(tangent, ray), tangent);
    const double threshold  = std::cos(10. * std::numbers::pi / 180.);
    const double limit      = threshold * glm::length(transverse);
    if (glm::dot(start, end) > threshold || glm::dot(start, transverse) > limit ||
        glm::dot(end, transverse) > limit) {
        const auto point   = (line[0] + line[1]) * .5;
        const auto outside = [&](std::uint32_t use, const auto& plane, Point direction) {
            const auto normal = glm::cross(plane.du_, plane.dv_);
            const auto base   = point - normal * glm::dot(point - plane.origin_, normal);
            const auto step   = base + 2. * ZoneTolerance() * direction;
            return Drop(shell, use, step, step) > ZoneTolerance();
        };
        if (outside(edge.x, left, start) || outside(edge.y, right, end)) {
            return {};
        }
    }
    const auto angle = [&](Point v) {
        const double t = std::atan2(glm::dot(tangent, glm::cross(start, v)), glm::dot(start, v));
        return t < 0. ? t + 2. * std::numbers::pi : t;
    };
    return angle(ray) > angle(end);
}

/**
 * @brief Selects one incident line per edge before retaining its parameter interval.
 * @param shell Sewn candidate.
 * @param priority Order of incident corners after gluing.
 */
void PlanarSeams::Select(const Boundary& shell, std::span<const std::uint64_t> priority) {
    primary_.resize(corners_.size());
    for (const auto edge : shell.edges_) {
        const bool first                  = KeepFirst(shell, edge, priority);
        primary_[first ? edge.x : edge.y] = 1;
    }
}

/**
 * @brief Resolves exterior probes and fresh UV trim tolerances.
 * @param shell Sewn candidate before snapshot publication.
 * @param bounds Locked limits at the start of the last weld.
 * @param turned Source-to-outward orientation flags.
 * @return Whether a transposed plane requires a shell rebuild.
 */
bool PlanarSeams::Resolve(
    const Boundary&                shell,
    const std::array<Point, 2>&    bounds,
    std::span<const unsigned char> turned) {
    bool inward             = false;
    const auto& [low, high] = bounds;
    const auto extension    = .5 * (high - low);
    const auto origin       = high + extension;

    /*
     * Closing the shell and then identifying the outside of the complete
     * boundary can touch different spatial lines. The latter search skips
     * an edge whose UV projection already enlarged its native tolerance.
     */
    for (unsigned pass = 0; pass < 2; ++pass) {
        SeamProbe probe{bounds, origin, {}, {}, true};
        if (!probe.Nearest(shell, pass == 1) ||
            !Visible(shell, probe.edge_, origin, probe.target_)) {
            break;
        }
        const auto selected = probe.edge_;
        const auto target   = probe.target_;
        const auto count    = zones_.size();
        Project(shell, selected.x);
        Project(shell, selected.y);
        const auto hit = Trace(shell, probe);
        if (!turned.empty()) {
            const auto sector = hit == UINT32_MAX ? Sector(shell, selected, turned, origin - target)
                                                  : std::optional<bool>{bool(turned[hit])};
            if (sector) {
                inward = *sector;
            } else {
                /*
                 * The shell retries its selected edge. The complete
                 * boundary retries the first surviving spatial edge.
                 */
                auto edge = selected;
                if (pass == 1) {
                    const auto use = std::ranges::find(primary_, 1);
                    if (use == primary_.end()) {
                        break;
                    }
                    edge = shell.edges_[shell.uses_[use - primary_.begin()].edge_];
                }
                for (double fraction : {.789, .189}) {
                    const auto source = fraction == .789 ? origin : low - extension;
                    const auto sample = SeamProbe::Sample(*this, shell, edge, fraction);
                    const auto front  = Trace(shell, {bounds, source, sample, edge, false});
                    if (front != UINT32_MAX) {
                        inward = bool(turned[front]);
                        break;
                    }
                    Project(shell, edge.x);
                    Project(shell, edge.y);
                    if (const auto value = Sector(shell, edge, turned, source - sample)) {
                        inward = *value;
                        break;
                    }
                }
            }
        }
        std::ranges::sort(zones_);
        zones_.erase(std::unique(zones_.begin(), zones_.end()), zones_.end());
        if (count == zones_.size() && turned.empty()) {
            break;
        }
    }
    return !turned.empty() && Rebuild(shell, turned, inward);
}

}
