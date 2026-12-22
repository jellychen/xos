/**
 * @file plane-cut.cc
 * @brief Clips oriented polygon loops without triangulating the input faces.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

#include "plane-cut.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <glm/common.hpp>
#include <glm/geometric.hpp>

namespace XOS::TS::Solid::Detail {
namespace {
using Point = glm::dvec3;
using Index = std::uint32_t;

/**
 * @brief Marker for an edge without a new interior intersection.
 */
constexpr auto kNone = std::numeric_limits<Index>::max();

/**
 * @brief Copies one complete face and shares any refinement forced by its neighbors.
 * @param body Unmodified source.
 * @param id Source face.
 * @param crossing Intersection indices by edge.
 * @return Original outward rings with any new edge vertices inserted.
 */
[[nodiscard]] PlanarFace Refine(const Body& body, std::size_t id, std::span<const Index> crossing) {
    PlanarFace face;
    face.plane_ = body.Shell().faces_[id].plane_;

    /*
     * Adjacent unselected faces need the same subdivision to avoid T-junctions.
     */
    for (const auto& loop : body.FaceLoops(id)) {
        auto& ring = face.outer_.empty() ? face.outer_ : face.holes_.emplace_back();
        ring.reserve(loop.size_);
        for (const auto& use : std::span(body.Shell().uses_).subspan(loop.first_, loop.size_)) {
            ring.push_back(use.vertex_);
            if (crossing[use.edge_] != kNone) {
                ring.push_back(crossing[use.edge_]);
            }
        }
    }
    return face;
}
}

/**
 * @brief Retains the plane orientation while removing tool scale and shear.
 * @param plane Cutter in model coordinates.
 * @return Stable orthonormal support or no frame for invalid data.
 */
std::optional<PlaneForm> CutFrame(const PlaneForm& plane) noexcept {
    /*
     * SmAxis2Placement keeps perpendicular axes after independent normalization.
     * Rebuilding Y from two more cross products perturbs tilted section lines.
     */
    const double u = glm::dot(plane.du_, plane.du_), v = glm::dot(plane.dv_, plane.dv_);
    if (!(u >= 1.e-24 && v >= 1.e-24 && std::isfinite(u) && std::isfinite(v) &&
          std::isfinite(glm::length(plane.origin_)))) {
        return {};
    }
    Point x = std::abs(u - 1.) > 1.e-14 ? plane.du_ / std::sqrt(u) : plane.du_;
    Point y = std::abs(v - 1.) > 1.e-14 ? plane.dv_ / std::sqrt(v) : plane.dv_;
    if (std::abs(glm::dot(x, y)) <= 1.e-12) {
        return PlaneForm{plane.origin_, x, y};
    }
    x                   = plane.du_ / std::sqrt(u);
    const Point  z      = glm::cross(x, plane.dv_);
    const double square = glm::dot(z, z);
    if (!(square > 1.e-24 && std::isfinite(square))) {
        return {};
    }
    y = glm::cross(z / std::sqrt(square), x);
    return PlaneForm{plane.origin_, x, y / glm::length(y)};
}

/**
 * @brief Builds one common intersection table for both sides.
 * @param shell Oriented planar input.
 * @param tool Cutting plane in world coordinates.
 * @param selected Empty for a full cut, otherwise one flag per face.
 * @return False for unsupported supports, invalid frames or a one-sided input.
 */
bool PlaneCut::Prepare(
    const Boundary&                shell,
    const PlaneForm&               tool,
    std::span<const unsigned char> selected) {
    const auto frame = CutFrame(tool);
    if (!frame || shell.vertices_.empty()) {
        return false;
    }

    /*
     * A straight chord must never silently replace a trimmed curve.
     */
    if (const auto& geometry = shell.geometry_) {
        for (const auto& support : geometry->surfaces_) {
            if (!std::get_if<PlaneForm>(support.Form())) {
                return false;
            }
        }
        for (const auto& edge : geometry->curves_) {
            if (edge) {
                return false;
            }
        }
    }
    frame_  = *frame;
    normal_ = glm::cross(frame_.du_, frame_.dv_);
    normal_ /= glm::length(normal_);
    const auto& uses = shell.uses_;
    points_          = shell.vertices_;
    distances_.reserve(points_.size());

    /*
     * Bound cancellation in the dot product locally. A vertex classified on
     * the plane keeps its original position and topological identity.
     */
    bool behind = false, ahead = false;
    for (const auto& point : points_) {
        const Point delta    = point - frame_.origin_;
        const auto  distance = glm::dot(normal_, delta);
        const auto  error    = 32. * std::numeric_limits<double>::epsilon() *
                           glm::dot(glm::abs(normal_), glm::abs(delta));
        if (!std::isfinite(distance) || !std::isfinite(error)) {
            return false;
        }
        const double d = std::abs(distance) <= error ? 0. : distance;
        distances_.push_back(d);
        behind |= d < 0.;
        ahead |= d > 0.;
    }
    if (!behind || !ahead) {
        missed_ = true;
        return false;
    }

    /*
     * Only a strict sign change creates a new point. Interpolate from the
     * nearer endpoint to avoid subtracting almost the full edge length.
     */
    crossing_.assign(shell.edges_.size(), kNone);
    for (Index i = 0; i < shell.edges_.size(); ++i) {
        const auto  pair  = shell.edges_[i];
        const auto& left  = uses[pair.x];
        const auto& right = uses[left.next_];
        if (!selected.empty() && !selected[shell.loops_[left.loop_].face_] &&
            !selected[shell.loops_[uses[pair.y].loop_].face_]) {
            continue;
        }
        auto a = left.vertex_, b = right.vertex_;
        if (std::abs(distances_[a]) > std::abs(distances_[b])) {
            std::swap(a, b);
        }
        const double x = distances_[a], y = distances_[b];
        if (x == 0. || (x > 0.) == (y > 0.)) {
            continue;
        }

        /*
         * Interpolation can leave adjacent intersections a few ulps apart
         * in the normal direction. Correct only a varying coordinate, choosing
         * the one contributing most to the signed distance along this edge.
         */
        const Point edge         = points_[b] - points_[a];
        const auto  contribution = glm::abs(normal_ * edge);
        int         axis         = contribution.y > contribution.x ? 1 : 0;
        if (contribution.z > contribution[axis]) {
            axis = 2;
        }
        if (!(contribution[axis] > 0.)) {
            return false;
        }
        Point        p     = points_[a] + edge * (x / (x - y));
        const double shift = glm::dot(normal_, p - frame_.origin_) / normal_[axis];
        const double scale = std::max(glm::length(edge), std::abs(p[axis]));
        if (!(std::abs(shift) <= 64. * std::numeric_limits<double>::epsilon() * scale)) {
            return false;
        }
        p[axis] -= shift;
        if (!(p[axis] >= std::min(points_[a][axis], points_[b][axis]) &&
              p[axis] <= std::max(points_[a][axis], points_[b][axis]))) {
            return false;
        }
        if (p == points_[a] || p == points_[b]) {
            return false;
        }
        crossing_[i] = Index(points_.size());
        points_.push_back(p);
        distances_.push_back(0.);
    }
    return true;
}

/**
 * @brief Routes intact faces and clips straddling faces in their own support planes.
 * @param body Unmodified source.
 * @param id Index in the original face table.
 * @param contours Workspace shared across faces and caps.
 * @param back Back pieces or unselected faces.
 * @param front Front pieces, null for edge refinement alone. May alias back for imprinting.
 * @return True if all fragments admit a simple oriented boundary.
 */
bool PlaneCut::Partition(
    const Body&              body,
    std::size_t              id,
    Contours&                contours,
    std::vector<PlanarFace>& back,
    std::vector<PlanarFace>* front) {
    if (!front) {
        back.push_back(Refine(body, id, crossing_));
        return true;
    }
    const auto& plane   = body.Shell().faces_[id].plane_;
    const Point outward = glm::cross(plane.du_, plane.dv_);
    const auto  uses    = body.FaceEdges(id);
    bool        behind = false, ahead = false;
    for (const auto& use : uses) {
        behind |= distances_[use.vertex_] < 0.;
        ahead |= distances_[use.vertex_] > 0.;
    }

    /*
     * A coplanar face belongs on the side containing its material.
     */
    if (!behind || !ahead) {
        const bool positive = ahead || (!behind && glm::dot(outward, normal_) < 0.);
        (positive ? *front : back).push_back(Refine(body, id, crossing_));
        return true;
    }

    return Clip(body.Shell(), uses, plane, contours, back, *front);
}

/**
 * @brief Clips one straddling face, including any interior loops.
 * @param shell Boundary holding all uses, including open sheets.
 * @param uses Face uses in global shell order.
 * @param plane Oriented face frame.
 * @param contours Shared scratch for assembling rings.
 * @param back Negative-side output.
 * @param front Positive-side output, may alias back.
 * @return True for two resolvable sets of oriented rings.
 */
bool PlaneCut::Clip(
    const Boundary&          shell,
    std::span<const EdgeUse> uses,
    const PlaneForm&         plane,
    Contours&                contours,
    std::vector<PlanarFace>& back,
    std::vector<PlanarFace>& front) {
    const auto outward = glm::cross(plane.du_, plane.dv_);

    /*
     * For a collinear boundary run the local inward direction is the
     * cross product of the face normal and the oriented edge tangent.
     */
    negative_.clear();
    positive_.clear();
    const auto line = glm::normalize(glm::cross(normal_, outward));
    if (!std::isfinite(glm::length(line))) {
        return false;
    }
    for (const auto& use : uses) {
        const auto a = use.vertex_, b = shell.uses_[use.next_].vertex_;
        const auto v = crossing_[use.edge_];
        const auto x = distances_[a], y = distances_[b];
        if (v != kNone) {
            (x < 0. ? negative_ : positive_).emplace_back(a, v);
            (y < 0. ? negative_ : positive_).emplace_back(v, b);
        } else {
            const auto sign = x == 0. && y == 0. ? glm::dot(line, points_[b] - points_[a]) : x + y;
            if (sign == 0.) {
                return false;
            }
            (sign < 0. ? negative_ : positive_).emplace_back(a, b);
        }
    }
    return contours.Trace(negative_, plane, line, back) &&
           contours.Trace(positive_, plane, line, front);
}

}
