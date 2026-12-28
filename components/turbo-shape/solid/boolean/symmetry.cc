/**
 * @file symmetry.cc
 * @brief Checks whether the reflected union leaves any unpaired material.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#include "material.h"

#include "boolean.h"
#include "overlay.h"
#include "solid/topo/round-profile.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <numeric>
#include <glm/common.hpp>
#include <glm/geometric.hpp>

namespace XOS::TS::Solid {
namespace {

using Point = glm::dvec3;
using Parts = std::vector<Body>;

/**
 * @brief Reflects a vector through the plane perpendicular to a unit normal.
 * @param v Vector to transform.
 * @param n Unit plane normal.
 * @return Reflected vector.
 */
Point Reflect(Point v, Point n) noexcept {
    return v - 2. * glm::dot(v, n) * n;
}

/**
 * @brief Reflects a point without subtracting large tangential coordinates.
 * @param p World position.
 * @param origin Point on the mirror plane.
 * @param n Unit plane normal.
 * @return Reflected world position.
 */
Point Image(Point p, Point origin, Point n) noexcept {
    return p - 2. * glm::dot(p - origin, n) * n;
}

/**
 * @brief Rebuilds the outward boundary of a reflected polyhedron.
 * @param source Planar component.
 * @param origin Point on the mirror plane.
 * @param n Unit plane normal.
 * @return Independent reflected body or an invalid candidate.
 */
Body ReflectedPlanes(const Body& source, Point origin, Point n) {
    if (source.IsExtrusion()) {
        auto  region = source.Profile();
        auto& frame  = region.frame_;
        frame = {Image(frame.origin_, origin, n), Reflect(frame.du_, n), Reflect(frame.dv_, n)};
        return Extrude(region, -source.Height());
    }

    /*
     * A reflection reverses handedness. Reverse every trim, including
     * holes, to keep the normals pointing out of the material.
     */
    const auto&        s = source.Shell();
    std::vector<Point> points;
    points.reserve(s.vertices_.size());
    for (const auto p : s.vertices_) {
        points.push_back(Image(p, origin, n));
    }
    std::vector<PlanarFace> faces(s.faces_.size());
    for (std::size_t i = 0; i < faces.size(); ++i) {
        auto&       face = faces[i];
        const auto& src  = s.faces_[i];
        for (unsigned j = 0; j < src.size_; ++j) {
            auto&      ring  = j ? face.holes_.emplace_back() : face.outer_;
            const auto edges = source.LoopEdges(src.first_ + j);
            ring.reserve(edges.size());
            for (auto it = edges.rbegin(); it != edges.rend(); ++it) {
                ring.push_back(it->vertex_);
            }
        }
    }
    return Body::FromFaces(points, faces);
}

/**
 * @brief Compares both end circles and the bore independently of chart seams.
 * @param a Source axial supports.
 * @param b Candidate reflected supports.
 * @param origin Mirror plane origin.
 * @param n Unit mirror normal.
 * @param epsilon Spatial roundoff allowance.
 * @return True for matching linear profiles, allowing the axis to reverse.
 */
bool RoundMatch(
    const Detail::RoundProfile& a,
    const Detail::RoundProfile& b,
    Point                       origin,
    Point                       n,
    double                      epsilon) noexcept {
    const auto& x = *a.outer_;
    const auto& y = *b.outer_;
    if (bool(a.inner_) != bool(b.inner_) ||
        (a.inner_ && std::abs(a.inner_->radius_ - b.inner_->radius_) > epsilon)) {
        return false;
    }
    const auto start = Image(x.origin_, origin, n);
    const auto end   = Image(x.origin_ + x.height_ * x.z_, origin, n);
    const auto tip   = y.origin_ + y.height_ * y.z_;
    const auto same  = [&](Point p, Point q, double r, double s) {
        return glm::distance(start, p) <= epsilon && glm::distance(end, q) <= epsilon &&
               std::abs(x.radius_ - r) <= epsilon && std::abs(x.end_radius_ - s) <= epsilon;
    };
    return same(y.origin_, tip, y.radius_, y.end_radius_) ||
           same(tip, y.origin_, y.end_radius_, y.radius_);
}

/**
 * @brief Joins components before reflection so internal partitions do not affect the answer.
 * @param parts Validated source snapshots.
 * @return Disjoint material components or no value if the union cannot be certified.
 */
std::optional<Parts> Joined(std::span<const Body> parts) {
    Parts                                result(parts.begin(), parts.end());
    std::vector<std::pair<Point, Point>> bounds;
    bounds.reserve(parts.size());
    for (const auto& part : parts) {
        const auto box = part.Bounds();
        if (!box) {
            return std::nullopt;
        }
        bounds.push_back(*box);
    }
    std::vector<std::size_t> order;

    /*
     * Defer ambiguous contacts until all bridges have had a chance to
     * merge. Every successful join strictly reduces the component count.
     */
    for (;;) {
        bool merged = false, unresolved = false;
        order.resize(result.size());
        std::iota(order.begin(), order.end(), 0);
        std::ranges::sort(order, {}, [&](auto i) { return bounds[i].first.x; });
        for (std::size_t u = 0; u < order.size() && !merged; ++u) {
            const auto  i = order[u];
            const auto& a = bounds[i];
            for (std::size_t v = u + 1; v < order.size(); ++v) {
                const auto  j = order[v];
                const auto& b = bounds[j];
                if (b.first.x > a.second.x) {
                    break;
                }
                if (glm::any(glm::lessThan(a.second, b.first)) ||
                    glm::any(glm::lessThan(b.second, a.first))) {
                    continue;
                }
                auto united = Boolean(result[i], result[j], BoolOp::UNION);
                if (!united || united->empty()) {
                    unresolved = true;
                } else if (united->size() == 1) {
                    result[i]      = std::move(united->front());
                    const auto box = result[i].Bounds();
                    if (!box) {
                        return std::nullopt;
                    }
                    bounds[i] = *box;
                    if (j + 1 != result.size()) {
                        bounds[j] = bounds.back();
                        result[j] = std::move(result.back());
                    }
                    bounds.pop_back();
                    result.pop_back();
                    merged = true;
                    break;
                }
            }
        }
        if (!merged) {
            if (unresolved) {
                return std::nullopt;
            }
            return result;
        }
    }
}

/**
 * @brief Compares the oriented planar boundaries when subtraction cannot close its remainder.
 * @param a First polyhedron.
 * @param b Reflected polyhedron.
 * @param epsilon Absolute spatial uncertainty.
 * @return Equality of all oriented supports or no value for an unresolved arrangement.
 */
std::optional<bool> SameBoundary(const Body& a, const Body& b, double epsilon) {
    const auto count = a.Shell().faces_.size() + b.Shell().faces_.size();
    if (count > 8000) {
        return std::nullopt;
    }
    std::vector<bool> used(count);
    Detail::Overlay   overlay;
    for (std::size_t i = 0; i < a.Shell().faces_.size(); ++i) {
        if (used[i]) {
            continue;
        }
        const auto& f = a.Shell().faces_[i].plane_;
        const auto  u = glm::normalize(f.du_);
        const auto  n = glm::normalize(glm::cross(u, f.dv_));
        const auto  v = glm::cross(n, u);
        overlay.Reset(epsilon);

        /*
         * Collect all faces on this oriented support. A missing plane is
         * already a witness, even if the remainder would touch along an edge.
         */
        std::size_t index = 0, edges = 0;
        bool        paired = false;
        for (const auto* piece : {&a, &b}) {
            const auto& s = piece->Shell();
            for (std::size_t j = 0; j < s.faces_.size(); ++j, ++index) {
                if (used[index]) {
                    continue;
                }
                const auto& plane  = s.faces_[j].plane_;
                const auto  normal = glm::normalize(glm::cross(plane.du_, plane.dv_));
                const auto  ring   = piece->FaceEdges(j);
                if (glm::dot(normal, n) <= 0. || glm::length(glm::cross(normal, n)) > 1e-10 ||
                    !std::ranges::all_of(ring, [&](const EdgeUse& use) {
                        return std::abs(glm::dot(s.vertices_[use.vertex_] - f.origin_, n)) <=
                               epsilon;
                    })) {
                    continue;
                }
                edges += ring.size();
                if (edges > Detail::Overlay::kSpanLimit) {
                    return std::nullopt;
                }
                used[index] = true;
                paired |= piece == &b;
                const auto node = [&](unsigned k) {
                    const auto p = s.vertices_[k] - f.origin_;
                    return overlay.Node({glm::dot(p, u), glm::dot(p, v)});
                };
                for (const auto& use : ring) {
                    const auto x = node(use.vertex_), y = node(s.uses_[use.next_].vertex_);
                    overlay.Add(x, y, piece == &a ? 1 : 4);
                }
            }
        }
        if (!used[i]) {
            return std::nullopt;
        }
        if (!paired) {
            return false;
        }
        const auto same = overlay.Equivalent();
        if (!same || !*same) {
            return same;
        }
    }
    return std::ranges::all_of(used, [](bool value) { return value; });
}

/**
 * @brief Tests the empty difference on a cap when the two extrusion axes agree.
 * @param source Source prism.
 * @param target Possible mirror counterpart.
 * @param origin Point on the mirror plane.
 * @param normal Unit mirror normal.
 * @param epsilon Absolute spatial uncertainty.
 * @param overlay Reusable plane arrangement.
 * @return Equal swept material or no value to request a three-dimensional test.
 */
std::optional<bool> PrismMatch(
    const Body&      source,
    const Body&      target,
    Point            origin,
    Point            normal,
    double           epsilon,
    Detail::Overlay& overlay) {
    const auto a = source.SketchFace(), b = target.SketchFace();
    if (!a || !b) {
        return std::nullopt;
    }
    const auto& x  = source.Shell().faces_[*a].plane_;
    const auto& y  = target.Shell().faces_[*b].plane_;
    const auto  nx = Reflect(glm::normalize(glm::cross(x.du_, x.dv_)), normal);
    const auto  ny = glm::normalize(glm::cross(y.du_, y.dv_));
    if (glm::length(glm::cross(nx, ny)) > 64. * std::numeric_limits<double>::epsilon()) {
        return std::nullopt;
    }

    /*
     * The sketch caps may correspond to opposite ends. The lateral
     * boundary is constant over the entire signed interval, so equal
     * endpoints and equal directed cap intervals suffice for the cut.
     */
    const bool aligned = glm::dot(nx, ny) > 0.;
    const auto depth   = std::abs(target.Height());
    const auto start   = glm::dot(Image(x.origin_, origin, normal) - y.origin_, ny);
    if (std::abs(start + (aligned ? 0. : depth)) > epsilon ||
        std::abs(std::abs(source.Height()) - depth) > epsilon) {
        return false;
    }
    const auto u = glm::normalize(y.du_);
    const auto v = glm::cross(ny, u);
    overlay.Reset(epsilon);
    const auto insert = [&](const Body& body, unsigned face, bool reflected) {
        const auto& s    = body.Shell();
        const auto  node = [&](unsigned i) {
            const auto p = s.vertices_[i];
            const auto q = (reflected ? Image(p, origin, normal) : p) - y.origin_;
            return overlay.Node({glm::dot(q, u), glm::dot(q, v)});
        };
        for (const auto& use : body.FaceEdges(face)) {
            const auto first = node(use.vertex_), last = node(s.uses_[use.next_].vertex_);
            const bool flip = reflected && aligned;
            overlay.Add(flip ? last : first, flip ? first : last, reflected ? 1u : 4u);
        }
    };
    insert(source, *a, true);
    insert(target, *b, false);
    return overlay.Equivalent();
}

/**
 * @brief Tests the reflected material against a disjoint set of connected components.
 * @param parts Normalized material components.
 * @param origin Mirror plane origin.
 * @param normal Unit plane normal.
 * @return A definitive comparison or no value for an unresolved reflected difference.
 */
std::optional<bool> Compare(std::span<const Body> parts, Point origin, Point normal) {
    Detail::Overlay                             overlay;
    std::vector<bool>                           consumed(parts.size());
    std::vector<std::pair<double, std::size_t>> centers;
    centers.reserve(parts.size());
    for (std::size_t i = 0; i < parts.size(); ++i) {
        centers.emplace_back(parts[i].Centroid().x, i);
    }
    std::sort(centers.begin(), centers.end());
    for (const auto& source : parts) {
        const auto center = source.Centroid();
        const auto image  = Image(center, origin, normal);
        const auto round  = Detail::ReadCompleteRoundProfile(source);
        const auto bound  = source.Bounds();
        if (!bound || !std::isfinite(glm::length(image))) {
            return std::nullopt;
        }
        const double scale = glm::length(bound->second - bound->first);
        const double epsilon =
            std::numeric_limits<double>::epsilon() *
            std::max(512. * scale, 16. * std::max(glm::length(center), glm::length(image)));
        if (!(epsilon < 1e-8 * scale)) {
            return std::nullopt;
        }

        /*
         * Centroid and volume can reject a pairing but never certify it.
         * The reflected connected component has to match one whole component
         * of the union. With equal volume an empty directed cut proves equality.
         */
        Body       reflected;
        bool       found = false, uncertain = false;
        const auto begin = std::lower_bound(
            centers.begin(), centers.end(), std::pair{image.x - epsilon * 16., std::size_t(0)});
        for (auto it = begin; it != centers.end() && it->first <= image.x + epsilon * 16.; ++it) {
            const auto  i     = it->second;
            const auto& other = parts[i];
            if (consumed[i] || glm::distance(other.Centroid(), image) > epsilon * 16. ||
                std::abs(source.Volume() - other.Volume()) >
                    1e-10 * std::max(source.Volume(), other.Volume())) {
                continue;
            }
            const auto target = Detail::ReadCompleteRoundProfile(other);
            if (round && target) {
                found = RoundMatch(*round, *target, origin, normal, epsilon);
            } else if (source.Shell().geometry_ || other.Shell().geometry_) {
                uncertain = true;
            } else if (auto caps = PrismMatch(source, other, origin, normal, epsilon, overlay)) {
                found = *caps;
            } else {
                if (!reflected) {
                    reflected = ReflectedPlanes(source, origin, normal);
                    if (!reflected) {
                        return std::nullopt;
                    }
                }
                auto       remainder = Boolean(other, reflected, BoolOp::CUT);
                const auto same      = remainder ? std::optional<bool>(remainder->empty())
                                                 : SameBoundary(other, reflected, epsilon);
                uncertain |= !same.has_value();
                found = same.value_or(false);
            }
            if (found) {
                consumed[i] = true;
                break;
            }
        }
        if (!found) {
            if (uncertain) {
                return std::nullopt;
            }
            return false;
        }
    }
    return true;
}

}

/**
 * @brief Tests reflection symmetry of the combined material of several solids.
 * @param parts Nonempty immutable solids expressed in one world frame.
 * @param origin Point on the mirror plane.
 * @param normal Finite nonzero plane normal.
 * @return True for equal material, false for a proven difference, or no value if indeterminate.
 */
std::optional<bool>
MirrorSymmetric(std::span<const Body> parts, glm::dvec3 origin, glm::dvec3 normal) {
    const auto length = std::hypot(normal.x, normal.y, normal.z);
    if (parts.empty() || !(length > 0. && std::isfinite(length)) ||
        !std::isfinite(glm::length(origin)) ||
        std::ranges::any_of(parts, [](const Body& b) { return !b; })) {
        return std::nullopt;
    }
    normal /= length;
    if (parts.size() == 1) {
        return Compare(parts, origin, normal);
    }
    const auto joined = Joined(parts);
    if (!joined) {
        return std::nullopt;
    }
    return Compare(*joined, origin, normal);
}

/**
 * @brief Tests reflection symmetry of one solid.
 * @param body Immutable source solid.
 * @param origin Point on the mirror plane.
 * @param normal Finite nonzero plane normal.
 * @return True for equal material, false for a proven difference, or no value if indeterminate.
 */
std::optional<bool> MirrorSymmetric(const Body& body, glm::dvec3 origin, glm::dvec3 normal) {
    return MirrorSymmetric(std::span(&body, 1), origin, normal);
}

}
