/**
 * @file boolean.cc
 * @brief Classifies planar shell boundaries by material on both sides of every support.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#include "boolean.h"
#include "round.h"
#include "sections.h"
#include "solid/runtime/work-scope.h"
#include "solid/topo/components.h"
#include "solid/topo/shell-audit.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <glm/common.hpp>
#include <glm/geometric.hpp>

namespace XOS::TS::Solid {
namespace {
using Point = glm::dvec3;
using Parts = std::vector<Body>;
using Faces = std::vector<PlanarFace>;

/**
 * @brief Tests whether sectioning may use only planes and straight edges.
 * @param body Immutable operand.
 * @return True if no exact curve or nonlinear support would be discarded.
 */
[[nodiscard]] bool Planar(const Body& body) noexcept {
    const auto& g = body.Shell().geometry_;
    if (!g) {
        return true;
    }
    return std::ranges::all_of(
               g->surfaces_,
               [](const Surface& s) { return std::get_if<PlaneForm>(s.Form()) != nullptr; }) &&
           std::ranges::none_of(g->curves_, [](const auto& c) { return bool(c); });
}

/**
 * @brief Collects distinct support planes, including oppositely oriented coincident faces only
 * once.
 * @param body Input shell.
 * @param epsilon World resolution.
 * @param planes Shared working frames for both operands.
 * @return False for an inconsistent support or excessive work.
 */
[[nodiscard]] bool Supports(const Body& body, double epsilon, std::vector<PlaneForm>& planes) {
    const auto& shell = body.Shell();
    for (unsigned i = 0; i < shell.faces_.size(); ++i) {
        const auto& face     = shell.faces_[i].plane_;
        const auto  normal   = glm::normalize(glm::cross(face.du_, face.dv_));
        const auto  x        = glm::normalize(face.du_);
        const auto  edges    = body.FaceEdges(i);
        const auto  origin   = shell.vertices_[edges.front().vertex_];
        const auto  contains = [&](const Point& start, const Point& n) {
            for (const auto& edge : edges) {
                if (!(std::abs(glm::dot(shell.vertices_[edge.vertex_] - start, n)) <= epsilon)) {
                    return false;
                }
            }
            return true;
        };
        if (!contains(origin, normal)) {
            return false;
        }
        const bool found = std::ranges::any_of(planes, [&](const PlaneForm& p) {
            const auto n = glm::cross(p.du_, p.dv_);
            return glm::length(glm::cross(normal, n)) < 1e-12 && contains(p.origin_, n);
        });
        if (!found) {
            planes.push_back({origin, x, glm::cross(normal, x)});
        }
    }
    return true;
}

/**
 * @brief Removes subdivision points only when every incident face follows a straight line.
 * @param points Canonical world vertices.
 * @param faces Candidate shell rings.
 * @param epsilon Maximum line residual.
 * @return True for noncollapsed rings.
 */
[[nodiscard]] bool Simplify(std::span<const Point> points, Faces& faces, double epsilon) {
    std::vector<unsigned char> corner(points.size());
    for (const auto& face : faces) {
        for (std::size_t i = 0; i <= face.holes_.size(); ++i) {
            const auto& ring     = i ? face.holes_[i - 1] : face.outer_;
            auto        previous = points[ring.back()];
            for (std::size_t j = 0; j < ring.size(); ++j) {
                const auto id = ring[j];
                const auto a  = points[id] - previous,
                           b  = points[ring[(j + 1) % ring.size()]] - points[id];
                if (glm::dot(a, b) <= 0. ||
                    glm::length(glm::cross(a, b)) > epsilon * glm::length(a + b)) {
                    corner[id] = 1;
                }
                previous = points[id];
            }
        }
    }

    /*
     * Keep a vertex introduced on an otherwise straight edge if the
     * neighboring face changes there. This avoids creating a T-junction.
     */
    for (auto& face : faces) {
        for (std::size_t i = 0; i <= face.holes_.size(); ++i) {
            auto& ring = i ? face.holes_[i - 1] : face.outer_;
            std::erase_if(ring, [&](unsigned v) { return !corner[v]; });
            if (ring.size() < 3) {
                return false;
            }
        }
    }
    return true;
}

/**
 * @brief Rejects geometric contacts that would be hidden by independently indexed components.
 * @param parts Individually validated planar shells.
 * @param epsilon Absolute contact threshold.
 * @return True for separated components.
 */
[[nodiscard]] bool Separated(const Parts& parts, double epsilon) {
    if (parts.size() < 2) {
        return true;
    }
    std::vector<Point>      points;
    std::vector<glm::uvec3> triangles;
    std::vector<unsigned>   labels;
    for (unsigned i = 0; i < parts.size(); ++i) {
        const auto& body  = parts[i];
        const auto& p     = body.Shell().vertices_;
        const auto  start = unsigned(points.size());
        points.insert(points.end(), p.begin(), p.end());
        for (const auto t : body.Triangles()) {
            triangles.push_back(t + start);
            labels.push_back(i);
        }
    }
    return Detail::SeparatedShell(points, triangles, labels, epsilon);
}

/**
 * @brief Resolves parallel extrusions with a constant material region over the result height.
 * @param a First source prism.
 * @param b Second source prism.
 * @param op Requested material selection.
 * @param epsilon Absolute resolution for height and separation tests.
 * @return Verified prismatic components or no value to request full support classification.
 */
[[nodiscard]] std::optional<Parts>
PrismBoolean(const Body& a, const Body& b, BoolOp op, double epsilon) {
    const auto& base      = a.Shell().faces_[*a.SketchFace()].plane_;
    const auto& other     = b.Shell().faces_[*b.SketchFace()].plane_;
    const auto  axis      = glm::normalize(glm::cross(base.dv_, base.du_));
    const auto  direction = glm::normalize(glm::cross(other.dv_, other.du_));
    if (glm::length(glm::cross(axis, direction)) > 32. * std::numeric_limits<double>::epsilon()) {
        return std::nullopt;
    }

    /*
     * Work in the first prism's inward direction even for negative sweeps.
     * Only a complete overlap of the required height can be swept in one pass.
     */
    const auto depth = std::abs(a.Height());
    const auto start = glm::dot(other.origin_ - base.origin_, axis);
    const auto end   = start + std::copysign(std::abs(b.Height()), glm::dot(axis, direction));
    const auto low = std::min(start, end), high = std::max(start, end);
    const auto begin = std::max(0., low), finish = std::min(depth, high);
    if (finish - begin <= epsilon || (op == BoolOp::UNION && (low != 0. || high != depth)) ||
        (op == BoolOp::CUT && (low > 0. || high < depth))) {
        return std::nullopt;
    }
    auto left = a.Profile(), right = b.Profile();
    right.frame_.origin_ -= start * axis;
    auto regions = RegionBoolean(left, right, op);
    if (!regions) {
        return std::nullopt;
    }

    /*
     * Preserve editable height and the original sketch orientation.
     */
    Parts parts;
    parts.reserve(regions->size());
    for (auto& region : *regions) {
        region.frame_.origin_ += begin * axis;
        if (!parts.emplace_back(Extrude(region, std::copysign(finish - begin, a.Height())))) {
            return std::nullopt;
        }
    }
    if (!Separated(parts, epsilon)) {
        return std::nullopt;
    }
    return parts;
}

/**
 * @brief Reconstructs regularized polygonal material directly on its original supports.
 * @param a First solid.
 * @param b Second solid.
 * @param op Material selection rule.
 * @return Complete components, a verified empty set, or no result on ambiguity.
 */
[[nodiscard]] std::optional<Parts> PlanarBoolean(const Body& a, const Body& b, BoolOp op) {
    Point low = a.Shell().vertices_.front(), high = low;
    for (const auto* source : {&a, &b}) {
        for (const auto& p : source->Shell().vertices_) {
            low  = glm::min(low, p);
            high = glm::max(high, p);
        }
    }

    /*
     * Preserve the scale of the local feature even when the entire model
     * is translated. Bound face-pair work before building any arrangements.
     */
    const auto span    = glm::length(high - low);
    const auto machine = std::numeric_limits<double>::epsilon();
    const auto epsilon =
        machine * std::max(256. * span, 8. * std::max(glm::length(low), glm::length(high)));
    const auto uses = a.Shell().uses_.size() + b.Shell().uses_.size();
    if (!(span > 0. && epsilon < 1e-9 * span) || uses > 65536) {
        return std::nullopt;
    }
    if (a.IsExtrusion() && b.IsExtrusion()) {
        if (auto result = PrismBoolean(a, b, op, epsilon)) {
            return result;
        }
    }
    std::vector<PlaneForm> planes;
    if (!Supports(a, epsilon, planes) || !Supports(b, epsilon, planes) ||
        planes.size() * uses > 64000000) {
        return std::nullopt;
    }
    Detail::Sections   sections;
    std::vector<Point> points;
    Faces              faces;
    faces.reserve(planes.size());
    for (const auto& plane : planes) {
        if (WorkScope::Cancelled() || !sections.Evaluate(a, b, op, plane, epsilon, points, faces)) {
            return std::nullopt;
        }
    }
    Parts result;
    if (faces.empty()) {
        if (op == BoolOp::UNION || (op == BoolOp::CUT && a.Volume() > b.Volume() * (1. + 1e-12))) {
            return std::nullopt;
        }
        return result;
    }
    if (!Simplify(points, faces, epsilon) || !Detail::BuildComponents(points, faces, result) ||
        !Separated(result, epsilon)) {
        return std::nullopt;
    }
    return result;
}

/**
 * @brief Evaluates two immutable bodies, including the empty and disjoint shortcuts.
 * @param a First body.
 * @param b Second body.
 * @param op Material selection rule.
 * @return Independent closed components, a valid empty set or no value on failure.
 */
std::optional<Parts> Combine(const Body& a, const Body& b, BoolOp op) {
    if (!a || !b || !Detail::ValidOperation(op)) {
        return std::nullopt;
    }
    if (&a.Shell() == &b.Shell()) {
        return op == BoolOp::CUT ? Parts{} : Parts{a};
    }

    /*
     * A separating axis proves that both input snapshots can be reused.
     * Exact contact is intentionally routed through boundary classification.
     */
    const auto left = a.Bounds(), right = b.Bounds();
    if (left && right &&
        (glm::any(glm::lessThan(left->second, right->first)) ||
         glm::any(glm::lessThan(right->second, left->first)))) {
        return op == BoolOp::INTERSECT ? Parts{} : op == BoolOp::CUT ? Parts{a} : Parts{a, b};
    }
    /*
     * A positive but unresolved overlap cannot be classified as empty.
     * Conservatively reject it before projection can weld the two limits.
     */
    if (left && right) {
        const auto overlap =
            glm::min(left->second, right->second) - glm::max(left->first, right->first);
        const auto span = glm::length(
            glm::max(left->second, right->second) - glm::min(left->first, right->first));
        const auto limit = 256. * std::numeric_limits<double>::epsilon() * span;
        for (int axis = 0; axis < 3; ++axis) {
            if (overlap[axis] > 0. && overlap[axis] <= limit) {
                return std::nullopt;
            }
        }
    }
    auto parts = Planar(a) && Planar(b) ? PlanarBoolean(a, b, op) : Detail::RoundBoolean(a, b, op);
    if (!parts) {
        return std::nullopt;
    }

    /*
     * An independent volume bound guards against publishing impossible
     * material even if every individual shell happens to be closed.
     */
    const double x = a.Volume(), y = b.Volume(), error = 1e-9 * (x + y);
    double       volume = 0.;
    for (const auto& part : *parts) {
        volume += part.Volume();
    }
    const double low  = op == BoolOp::UNION ? std::max(x, y)
                        : op == BoolOp::CUT ? std::max(0., x - y)
                                            : 0.;
    const double high = op == BoolOp::UNION ? x + y : op == BoolOp::CUT ? x : std::min(x, y);
    if (!(volume >= low - error && volume <= high + error)) {
        return std::nullopt;
    }
    return parts;
}
}

/**
 * @brief Checks for a stop before calculation and again before publishing any result.
 * @param a First immutable body.
 * @param b Second immutable body.
 * @param op Material selection rule.
 * @return Checked components, an empty set for no material, or no value on failure or stop.
 */
std::optional<std::vector<Body>> Boolean(const Body& a, const Body& b, BoolOp op) {
    if (WorkScope::Cancelled()) {
        return {};
    }
    auto result = Combine(a, b, op);
    if (result && WorkScope::Cancelled()) {
        return {};
    }
    return result;
}

}
