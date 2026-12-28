/**
 * @file patch-audit.cc
 * @brief Rejects folded tensor charts, inseparable face hulls and invalid packed incidence.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#include "patch-shell.h"
#include "planar-seam.h"
#include "affine-audit.h"
#include "helix-audit.h"
#include "ruled-separation.h"
#include "skin-separation.h"
#include "axial-separation.h"
#include "fillet-separation.h"
#include "wall-trim.h"

#include "solid/surface/revolved-patch.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>
#include <map>
#include <glm/geometric.hpp>

namespace XOS::TS::Solid {

namespace Detail {
namespace {
using Point     = glm::dvec3;
using SeamHulls = std::map<unsigned, std::vector<glm::dvec4>>;

/**
 * @brief Convex control hull and candidate separating directions in a local frame.
 */
struct FaceHull {
    /**
     * @brief Vertices in the incidence graph and hull points relative to the common origin.
     */
    std::vector<unsigned> vertices_;
    std::vector<Point>    points_;

    /**
     * @brief Center and chart directions, including the projected normal.
     */
    Point                center_{};
    std::array<Point, 3> axes_{};
    std::array<Point, 2> limits_{};
};

/**
 * @brief Requires a one-to-one projection of the tensor interior with a consistent sense.
 * @details With separable positive weights each rational partial derivative lies in
 * the cone of its forward control differences. The oriented cones must not cross.
 * The test allows a collapsed outer side but no zero interior control segment.
 * @param net Clamped tensor chart.
 * @param hull Cartesian control points in row-major order, receives projection axes.
 * @param epsilon Model-scale resolution.
 * @param work Remaining direction comparisons.
 * @return False for an uncertified chart, including unsupported coupled weights.
 */
bool Regular(const Tensor& net, FaceHull& hull, double epsilon, std::size_t& work) {
    const auto                        nu = net.basis_[0].Count(), nv = net.basis_[1].Count();
    const auto&                       points   = hull.points_;
    const auto&                       controls = net.controls_;
    std::array<std::vector<Point>, 2> directions;
    for (std::size_t j = 0; j < nv; ++j) {
        for (std::size_t i = 0; i < nu; ++i) {
            const auto id     = j * nu + i;
            const auto weight = controls[id].w / controls[i].w;
            const auto ratio  = controls[j * nu].w / controls[0].w;
            if (!(std::abs(weight - ratio) <= 1e-14 * ratio && std::isfinite(weight))) {
                return false;
            }
            for (int axis = 0; axis < 2; ++axis) {
                if (axis ? !j : !i) {
                    continue;
                }
                const auto delta  = points[id] - points[id - (axis ? nu : 1)];
                const auto length = glm::length(delta);
                const auto outer  = axis ? i == 0 || i + 1 == nu : j == 0 || j + 1 == nv;
                if (!(length > epsilon)) {
                    if (!outer) {
                        return false;
                    }
                    continue;
                }
                directions[axis].push_back(delta / length);
            }
        }
    }
    auto& axes = hull.axes_;
    axes[0]    = (points[nu - 1] - points[0]) + (points.back() - points[nu * (nv - 1)]);
    axes[1]    = (points[nu * (nv - 1)] - points[0]) + (points.back() - points[nu - 1]);
    axes[2]    = glm::cross(axes[0], axes[1]);
    for (auto& d : axes) {
        const auto length = glm::length(d);
        if (!(length > 0. && std::isfinite(length))) {
            return false;
        }
        d /= length;
    }
    const auto& u = directions[0];
    const auto& v = directions[1];
    if (u.empty() || v.empty() || u.size() > work / v.size()) {
        return false;
    }
    work -= u.size() * v.size();
    for (const auto b : v) {
        if (!(glm::dot(glm::cross(axes[0], b), axes[2]) > 1e-10)) {
            return false;
        }
    }
    for (const auto a : u) {
        const auto n = glm::cross(axes[2], a);
        if (!(glm::dot(n, axes[1]) > 1e-10)) {
            return false;
        }
        for (const auto b : v) {
            if (!(glm::dot(n, b) >= -1e-13)) {
                return false;
            }
        }
    }
    return true;
}

/**
 * @brief Bounds an angularly monotone cylinder profile by its endpoint tangents.
 * @details The base spans the complete longitude interval certified by BindProfile.
 * Extruding its tangent triangle encloses every rail and all points between the rails.
 * @param shell Validated wall trims and shared positions.
 * @param face Index of the profiled wall.
 * @param wall Rephased circular support.
 * @param hull Receives the six support bounds and the candidate separating axes.
 * @return False if the interval needs a half-cylinder bound instead.
 */
bool EncloseProfile(const Boundary& shell, unsigned face, const AxialForm& wall, FaceHull& hull) {
    const auto& loop = shell.loops_[shell.faces_[face].first_];
    const auto& g    = *shell.geometry_;
    for (unsigned id = loop.first_; id < loop.first_ + loop.size_; ++id) {
        if (g.sides_[id] != kProfileBase) {
            continue;
        }
        const auto ray = [&](unsigned use) {
            const auto p = shell.vertices_[shell.uses_[use].vertex_] - wall.origin_;
            return glm::normalize(p - glm::dot(p, wall.z_) * wall.z_);
        };
        const auto a = ray(id), b = ray(shell.uses_[id].next_);
        const auto divisor = 1. + glm::dot(a, b);
        if (!(divisor > .5)) {
            return false;
        }
        const auto apex = (a + b) / divisor;
        hull.axes_      = {a, b, wall.z_};
        for (unsigned j = 0; j < 2; ++j) {
            const auto center =
                wall.origin_ - shell.vertices_.front() + (j * wall.height_) * wall.z_;
            for (const auto point : {a, apex, b}) {
                hull.points_.push_back(center + wall.radius_ * point);
            }
        }
        return true;
    }
    return false;
}

/**
 * @brief Builds an enclosing control hull for either a plane or a tensor face.
 * @param shell Bound incidence.
 * @param face Face being checked.
 * @param hull Local control points and separating axes.
 * @param refined Certified spline hulls after subdivision.
 * @param epsilon Absolute numerical resolution.
 * @param work Remaining comparison budget.
 * @return True if a regular support is available.
 */
bool Enclose(
    const Boundary&  shell,
    unsigned         face,
    FaceHull&        hull,
    const SeamHulls& refined,
    double           epsilon,
    std::size_t&     work) {
    const auto& g      = *shell.geometry_;
    const auto& f      = shell.faces_[face];
    const auto& origin = shell.vertices_.front();
    const auto* net    = std::get_if<Tensor>(g.surfaces_[face].Form());
    for (unsigned l = f.first_; l < f.first_ + f.size_; ++l) {
        const auto& loop = shell.loops_[l];
        for (unsigned k = 0; k < loop.size_; ++k) {
            const auto& use = shell.uses_[loop.first_ + k];
            hull.vertices_.push_back(use.vertex_);
            if (!net) {
                hull.points_.push_back(shell.vertices_[use.vertex_] - origin);
                if (const auto& curve = g.curves_[use.edge_]) {
                    const auto it    = refined.find(use.edge_);
                    const auto poles = it == refined.end()
                                           ? curve->Controls()
                                           : std::span<const glm::dvec4>(it->second);
                    for (const auto p : poles) {
                        hull.points_.push_back(Point(p) / p.w - origin);
                    }
                }
            }
        }
    }
    if (net) {
        hull.points_.reserve(net->controls_.size());
        for (const auto p : net->controls_) {
            hull.points_.push_back(Point(p) / p.w - origin);
        }
        /*
         * A half-turn of a cylinder or frustum has a tangent normal to its chord at both endpoints.
         * Its factory builds positive quadratic spans over a strictly increasing
         * angular interval, positive radii and distinct axial levels. The generic strict
         * projection test would reject its end tangents.
         */
        if (const auto* support = g.surfaces_[face].LinearSupport()) {
            const auto chord = hull.points_[net->basis_[0].Count() - 1] - hull.points_.front();
            if (!(glm::length(chord) > epsilon && support->height_ > epsilon)) {
                return false;
            }
            hull.axes_[0] = glm::normalize(chord);
            hull.axes_[1] = support->z_;
            hull.axes_[2] = glm::cross(hull.axes_[0], hull.axes_[1]);
            for (unsigned k = 0; k < 2; ++k) {
                const auto corner = hull.points_[k * (net->basis_[0].Count() - 1)];
                hull.limits_[k]   = glm::cross(support->z_, corner + (origin - support->origin_));
            }
        } else if (!Regular(*net, hull, epsilon, work) && !DomeAxes(*net, epsilon, hull.axes_)) {
            /*
             * Half-turn tangents become parallel to the projection plane at
             * both rims. Angular order and a monotone axial profile still
             * certify injectivity without requiring a regular projection.
             */
            const auto patch = RecognizeRevolution(g.surfaces_[face]);
            if (!patch || patch->sweep_ >= 2. * std::numbers::pi - 1e-11) {
                return false;
            }
            const auto axis = patch->turn_.axis_;
            const auto x = glm::normalize(hull.points_.front() + (origin - patch->turn_.origin_));
            hull.axes_   = {x, glm::cross(axis, x), axis};
        }
        /*
         * A slanted section shared by two rolling cylinders can be the only
         * separating plane. Recover its normal from each curved end row.
         * Separate still checks every control on both faces along the axis.
         */
        const auto width = net->basis_[0].Count();
        if (!g.surfaces_[face].LinearSupport() && width >= 3 && net->basis_[1].Count() == 2) {
            for (unsigned j = 0; j < 2; ++j) {
                const auto i    = j * width;
                const auto a    = hull.points_[i + width / 2] - hull.points_[i];
                const auto b    = hull.points_[i + width - 1] - hull.points_[i];
                hull.limits_[j] = glm::cross(a, b);
            }
        }
    } else if (const auto* axis = g.surfaces_[face].LinearSupport()) {
        /*
         * The four corners of each circumscribed square enclose the
         * complete turn. An angular trim can never leave this hull.
         */
        const auto y       = glm::cross(axis->z_, axis->x_);
        hull.axes_         = {axis->x_, y, axis->z_};
        const bool profile = g.sides_[shell.loops_[f.first_].first_] >= kProfileBase;
        const bool bounded = profile && EncloseProfile(shell, face, *axis, hull);
        for (unsigned j = 0; !bounded && j < 2; ++j) {
            const auto center = (axis->origin_ - origin) + j * axis->height_ * axis->z_;
            const auto radius = j ? axis->end_radius_ : axis->radius_;
            // Profile frames place the entire half-turn opposite positive X.
            for (const double x : {-1., profile ? 0. : 1.}) {
                for (const double v : {-1., 1.}) {
                    hull.points_.push_back(center + radius * (x * axis->x_ + v * y));
                }
            }
        }
    } else {
        const auto& plane = f.plane_;
        hull.axes_        = {plane.du_, plane.dv_, glm::cross(plane.du_, plane.dv_)};
    }
    for (const auto p : hull.points_) {
        hull.center_ += p;
    }
    hull.center_ /= double(hull.points_.size());
    std::sort(hull.vertices_.begin(), hull.vertices_.end());
    return std::isfinite(glm::length(hull.center_));
}

/**
 * @brief Certifies radial clearance even when the control hulls overlap.
 * @details Distance from the inner axis to the outer line is convex in height.
 * Its endpoint maximum plus the larger inner rim radius bounds the entire inner surface.
 * @param a First bounded chart.
 * @param b Second bounded chart.
 * @param margin Clearance required for rounding and trim discrepancies.
 * @return True only when one entire chart lies strictly inside both radii of the other wall.
 */
bool NestedWalls(const Surface& a, const Surface& b, double margin) {
    const auto* first  = a.LinearSupport();
    const auto* second = b.LinearSupport();
    if (!first || !second) {
        return false;
    }
    const bool  smaller = first->radius_ < second->radius_;
    const auto& inner   = smaller ? *first : *second;
    const auto& outer   = smaller ? *second : *first;
    const auto& limits  = (smaller ? a : b).Domain().range_[1];
    const auto  large   = std::max(inner.radius_, inner.end_radius_);
    const auto  small   = std::min(outer.radius_, outer.end_radius_);
    if (!limits || !(large + margin < small)) {
        return false;
    }
    const auto offset    = inner.origin_ - outer.origin_;
    const auto scale     = glm::length(offset) + std::max(std::abs(limits->x), std::abs(limits->y));
    const auto clearance = small - large - margin - 1e-11 * (small + scale);
    for (const auto v : {limits->x, limits->y}) {
        if (!(glm::length(glm::cross(offset + v * inner.z_, outer.z_)) < clearance)) {
            return false;
        }
    }
    return true;
}

/**
 * @brief Recognizes a ruled closure joining opposite trims of an axial wall.
 * @details Every ruling between distinct rays of a positive cone lies
 * inside the cone except at the two incident rails. BindWall proves
 * separation of the complete rail sectors. The remaining tolerance strips
 * use each edge's existing gap bound.
 * @param shell Oriented shell with validated edge maps.
 * @param face Candidate linear axial wall.
 * @param other Candidate ruled tensor surface.
 * @return True for matching opposite rails and linear interpolation across them.
 */
bool ClosesWall(const Boundary& shell, unsigned face, unsigned other) noexcept {
    const auto& g   = *shell.geometry_;
    const auto* net = std::get_if<Tensor>(g.surfaces_[other].Form());
    if (!net || !std::get_if<AxialForm>(g.surfaces_[face].Form())) {
        return false;
    }
    const auto& loop = shell.loops_[shell.faces_[face].first_];
    unsigned    mask = 0;
    for (unsigned id = loop.first_; id < loop.first_ + loop.size_; ++id) {
        if (g.sides_[id] < 2) {
            continue;
        }
        const auto pair = shell.edges_[shell.uses_[id].edge_];
        const auto mate = pair.x == id ? pair.y : pair.x;
        if (shell.loops_[shell.uses_[mate].loop_].face_ != other || g.sides_[mate] >= 4) {
            return false;
        }
        const auto axis = g.sides_[mate] < 2 ? 1 : 0;
        if (net->basis_[axis].Count() != 2 || net->basis_[axis].Degree() != 1 ||
            g.transverse_[mate] != glm::dvec2(net->basis_[axis].Range()[g.sides_[mate] % 2])) {
            return false;
        }
        mask |= 1u << g.sides_[mate];
    }
    return mask == 3 || mask == 12;
}

/**
 * @brief Tests a notch against one or both halves of a cylindrical profile.
 * @details At each height the squared distance to the external axis is
 * constant plus a cosine. On an inward semicircle its maximum lies on
 * one of the two rails. Both rails must belong to the same outer cylinder.
 * @param shell Candidate with certified edge gaps.
 * @param wall Profile cylinder.
 * @param other Candidate fillet or straight continuation.
 * @param epsilon Positional clearance.
 * @return True for a sector with no second contact in its interior.
 */
bool InwardSector(const Boundary& shell, const AxialForm& wall, unsigned other, double epsilon) {
    const auto& g    = *shell.geometry_;
    const auto& loop = shell.loops_[shell.faces_[other].first_];
    if (loop.size_ != 4) {
        return false;
    }
    const auto* band   = g.Band(other);
    const auto* inner  = g.surfaces_[other].CylinderSupport();
    const auto* tensor = std::get_if<Tensor>(g.surfaces_[other].Form());
    if (!tensor || (!band && (!inner || tensor->basis_[1].Count() != 2))) {
        return false;
    }
    const auto center = band ? band->frame_.origin_ : inner->origin_;
    const auto axis   = band ? glm::cross(band->frame_.du_, band->frame_.dv_) : inner->z_;
    if (glm::length(glm::cross(axis, wall.z_)) > 1e-12) {
        return false;
    }
    const auto d       = center - wall.origin_;
    const auto outward = d - glm::dot(d, axis) * axis;
    const auto inward  = [&](const Point& p) {
        return glm::dot(p - center, outward) < -epsilon * wall.radius_;
    };
    for (const auto p : tensor->controls_) {
        if (!inward(Point(p) / p.w)) {
            return false;
        }
    }
    unsigned rails = 0;
    for (unsigned id = loop.first_; id < loop.first_ + loop.size_; ++id) {
        if (g.sides_[id] < 2) {
            continue;
        }
        const auto& use     = shell.uses_[id];
        const auto  pair    = shell.edges_[use.edge_];
        const auto  mate    = pair.x == id ? pair.y : pair.x;
        const auto  face    = shell.loops_[shell.uses_[mate].loop_].face_;
        const auto* support = g.surfaces_[face].CylinderSupport();
        if (!support || std::abs(support->radius_ - wall.radius_) > epsilon ||
            glm::length(glm::cross(support->origin_ - wall.origin_, wall.z_)) > epsilon ||
            glm::length(glm::cross(support->z_, wall.z_)) > 1e-12 ||
            g.sides_[mate] != (band ? kProfileArc : kProfileRise)) {
            return false;
        }
        if (!band) {
            const auto& span = g.maps_[id].nodes_;
            if (span.empty() || !inward(shell.vertices_[use.vertex_]) ||
                g.curves_[use.edge_]->Controls().size() != 2 ||
                std::abs(g.transverse_[id].x - g.transverse_[id].y) > 1e-10) {
                return false;
            }
        }
        ++rails;
    }
    return rails == 2;
}

/**
 * @brief Proves that the interior of a plane stays inside a profiled cylinder.
 * @details Cylinder contact is allowed on certified boundary arcs and generators.
 * Every other edge must lie in the convex disk, with no unpaired axial generator.
 * @param shell Checked edge pairs.
 * @param face Profile wall.
 * @param other Candidate plane.
 * @param epsilon Positional clearance.
 * @param work Remaining boundary checks.
 * @return True when no plane interior point can cross the wall.
 */
bool InsideProfile(
    const Boundary& shell,
    unsigned        face,
    unsigned        other,
    double          epsilon,
    std::size_t&    work) {
    const auto& g     = *shell.geometry_;
    const auto& plane = shell.faces_[other];
    const auto* wall  = g.surfaces_[face].CylinderSupport();
    if (!wall || g.sides_[shell.loops_[shell.faces_[face].first_].first_] < kProfileBase) {
        return false;
    }
    if (!std::get_if<PlaneForm>(g.surfaces_[other].Form())) {
        return InwardSector(shell, *wall, other, epsilon);
    }
    const auto radial = [&](const Point& p) { return glm::cross(p - wall->origin_, wall->z_); };
    const auto onWall = [&](unsigned id) {
        const auto  pair     = shell.edges_[shell.uses_[id].edge_];
        const auto  opposite = id == pair.x ? pair.y : pair.x;
        const auto  mate     = shell.loops_[shell.uses_[opposite].loop_].face_;
        const auto* support  = g.surfaces_[mate].CylinderSupport();
        return support && std::abs(support->radius_ - wall->radius_) <= epsilon &&
               glm::length(radial(support->origin_)) <= epsilon &&
               glm::length(glm::cross(support->z_, wall->z_)) <= 1e-12;
    };
    for (unsigned i = plane.first_; i < plane.first_ + plane.size_; ++i) {
        const auto& loop = shell.loops_[i];
        if (loop.size_ > work) {
            return false;
        }
        work -= loop.size_;
        bool previous = onWall(loop.first_ + loop.size_ - 1);
        for (unsigned id = loop.first_; id < loop.first_ + loop.size_; ++id) {
            const auto& u         = shell.uses_[id];
            const bool  shared    = onWall(id);
            const auto  a         = radial(shell.vertices_[u.vertex_]);
            const auto  r         = glm::length(a);
            const auto  prior     = id == loop.first_ ? loop.first_ + loop.size_ - 1 : id - 1;
            const auto  contact   = shared ? u.edge_ : shell.uses_[prior].edge_;
            const auto  allowance = !g.bands_.empty() && (shared || previous)
                                        ? std::min(.00005, g.tolerances_[contact])
                                        : 0.;
            if (r > wall->radius_ + std::max(epsilon, allowance) ||
                (!shared && !previous && r >= wall->radius_ - epsilon)) {
                return false;
            }
            previous = shared;
            if (shared) {
                continue;
            }
            const auto& curve = g.curves_[u.edge_];
            if (curve && curve->Controls().size() > 2) {
                const auto pair     = shell.edges_[u.edge_];
                const auto mate     = pair.x == id ? pair.y : pair.x;
                const auto neighbor = shell.loops_[shell.uses_[mate].loop_].face_;
                if (g.sides_[mate] >= 2 || !InwardSector(shell, *wall, neighbor, epsilon)) {
                    return false;
                }
                continue;
            }
            const auto b = radial(shell.vertices_[shell.uses_[u.next_].vertex_]);
            if (r >= wall->radius_ - epsilon && glm::length(b - a) <= epsilon) {
                return false;
            }
        }
    }
    return true;
}

/**
 * @brief Separates the nonincident corners of two oblique quadrilateral hulls.
 * @param shell Shared vertex positions.
 * @param a First four-corner hull.
 * @param b Second four-corner hull.
 * @param epsilon Required clearance away from the shared point or edge.
 * @return True if the only possible contact is their common topological boundary.
 */
bool SeparateCorners(const Boundary& shell, const FaceHull& a, const FaceHull& b, double epsilon) {
    if (a.vertices_.size() != 4 || b.vertices_.size() != 4) {
        return false;
    }
    std::array<Point, 2> seam;
    unsigned             common = 0;
    for (const auto p : a.points_) {
        if (std::ranges::find(b.points_, p) != b.points_.end()) {
            if (common == 2) {
                return false;
            }
            seam[common++] = p;
        }
    }
    unsigned shared = 0;
    for (const auto id : a.vertices_) {
        if (std::ranges::binary_search(b.vertices_, id)) {
            const auto p = shell.vertices_[id] - shell.vertices_.front();
            if (std::find(seam.begin(), seam.begin() + common, p) == seam.begin() + common) {
                return false;
            }
            ++shared;
        }
    }
    if (common == 0 || shared != common ||
        (common == 2 && !(glm::distance(seam[0], seam[1]) > epsilon))) {
        return false;
    }
    const auto           along = common == 2 ? glm::normalize(seam[1] - seam[0]) : Point{};
    std::array<Point, 6> offsets, units;
    unsigned             count = 0;
    for (const auto* hull : {&a, &b}) {
        for (const auto p : hull->points_) {
            if (p == seam[0] || (common == 2 && p == seam[1])) {
                continue;
            }
            auto d = hull == &a ? seam[0] - p : p - seam[0];
            d -= glm::dot(d, along) * along;
            if (count >= offsets.size() || !(glm::length(d) > epsilon)) {
                return false;
            }
            offsets[count] = d;
            units[count++] = glm::normalize(d);
        }
    }

    /*
     * Reflect one side about the joint. A separating plane is a
     * hemisphere containing all signed directions. Its smallest cap
     * is defined by a pair of extreme rays or by three boundary rays.
     * Always check the unscaled distances before accepting a candidate.
     */
    const auto test = [&](Point normal) {
        normal -= glm::dot(normal, along) * along;
        const auto length = glm::length(normal);
        if (!(length > 1.e-12)) {
            return false;
        }
        normal /= length;
        if (std::abs(glm::dot(normal, along)) > 1.e-12) {
            return false;
        }
        for (unsigned i = 0; i < count; ++i) {
            if (!(glm::dot(normal, offsets[i]) > epsilon)) {
                return false;
            }
        }
        return true;
    };
    for (unsigned i = 0; i < count; ++i) {
        for (unsigned j = 0; j < i; ++j) {
            if (test(units[i] + units[j])) {
                return true;
            }
            if (common == 1) {
                for (unsigned k = 0; k < j; ++k) {
                    const auto n = glm::cross(units[j] - units[i], units[k] - units[i]);
                    if (test(n) || test(-n)) {
                        return true;
                    }
                }
            }
        }
    }
    return false;
}

/**
 * @brief Tests for strict separation except at incident hull boundaries.
 * @param shell Shared vertex positions.
 * @param a First chart.
 * @param b Second chart.
 * @param epsilon Model-scale numerical tolerance.
 * @param work Remaining projection budget.
 * @return False when the two hulls have no verified separating direction.
 */
bool Separate(
    const Boundary& shell,
    const FaceHull& a,
    const FaceHull& b,
    double          epsilon,
    std::size_t&    work) {
    const auto contact = std::ranges::any_of(a.vertices_, [&](auto id) {
        return std::binary_search(b.vertices_.begin(), b.vertices_.end(), id);
    });
    const auto delta   = b.center_ - a.center_;
    const auto test    = [&](Point n) {
        const auto length = glm::length(n);
        const auto cost   = a.points_.size() + b.points_.size();
        if (!(length > 0.) || cost > work) {
            return false;
        }
        work -= cost;
        n /= (glm::dot(n, delta) < 0. ? -length : length);
        if (!(glm::dot(delta, n) > epsilon)) {
            return false;
        }
        auto       high = glm::dot(a.points_.front(), n), low = glm::dot(b.points_.front(), n);
        const auto margin = contact ? -epsilon : epsilon;
        for (const auto p : a.points_) {
            high = std::max(high, glm::dot(p, n));
            if (high + margin >= low) {
                return false;
            }
        }
        for (const auto p : b.points_) {
            low = std::min(low, glm::dot(p, n));
            if (high + margin >= low) {
                return false;
            }
        }
        return true;
    };
    for (int d = 0; d < 3; ++d) {
        Point axis{};
        axis[d] = 1.;
        if (test(axis) || test(a.axes_[d]) || test(b.axes_[d])) {
            return true;
        }
    }
    if (test(delta) || test(a.limits_[0]) || test(a.limits_[1]) || test(b.limits_[0]) ||
        test(b.limits_[1])) {
        return true;
    }
    if (!contact && a.points_.size() >= 2 && b.points_.size() >= 2) {
        /*
         * Opposite walls on adjacent runs can each reach the joint
         * plane at a different edge. Tilt that plane toward the gap
         * between their terminal rows, testing the full control hulls.
         */
        const auto ends = [&](const auto& x, const auto& y) {
            const auto along  = x.back() - x[x.size() - 2];
            const auto gap    = y.front() - x.back();
            const auto cross  = glm::cross(along, gap);
            const auto length = glm::length(cross);
            if (!(length > epsilon * glm::length(along))) {
                return false;
            }
            const auto n      = cross / length;
            const auto across = glm::normalize(glm::cross(n, along));
            const auto width  = glm::dot(across, gap);
            if (!(width > 8. * epsilon)) {
                return false;
            }
            const auto tilt = (8. * epsilon / width) * across;
            return test(n + tilt) || test(n - tilt);
        };
        if (ends(a.points_, b.points_) || ends(b.points_, a.points_)) {
            return true;
        }
    }
    if (contact && a.points_.size() == 4 && b.points_.size() == 4 && work >= 512) {
        work -= 512;
        if (SeparateCorners(shell, a, b, epsilon)) {
            return true;
        }
    }
    for (const auto u : a.axes_) {
        for (const auto v : b.axes_) {
            if (test(glm::cross(u, v))) {
                return true;
            }
        }
    }
    return false;
}
}

/**
 * @brief Checks chart orientation, separation and a welded shell at model scale.
 * @param shell Candidate with verified topology and bound edge maps.
 * @return False on contact, unsupported geometry or budget exhaustion.
 */
bool ValidatePatches(const Boundary& shell) {
    auto lo = shell.vertices_.front(), hi = lo;
    for (const auto p : shell.vertices_) {
        lo = glm::min(lo, p);
        hi = glm::max(hi, p);
    }
    const auto& g      = *shell.geometry_;
    const auto  size   = glm::length(hi - lo);
    const auto epsilon = std::max(1e-11 * size, 2e-14 * std::max(glm::length(lo), glm::length(hi)));
    std::size_t             work = 64u << 20;
    SeamHulls               refined;
    std::vector<glm::uvec2> partitions;
    for (unsigned e = 0; e < shell.edges_.size(); ++e) {
        const auto pair = shell.edges_[e];
        if (!g.curves_[e] || g.curves_[e]->Controls().size() <= 2 || g.sides_[pair.x] != 4 ||
            g.sides_[pair.y] != 4) {
            continue;
        }
        const auto              a = shell.loops_[shell.uses_[pair.x].loop_].face_;
        const auto              b = shell.loops_[shell.uses_[pair.y].loop_].face_;
        std::vector<glm::dvec4> poles;
        if (!std::get_if<PlaneForm>(g.surfaces_[a].Form()) ||
            !std::get_if<PlaneForm>(g.surfaces_[b].Form()) ||
            !PlanarPartition(shell, e, epsilon, work, poles)) {
            return false;
        }
        if (!poles.empty()) {
            refined.emplace(e, std::move(poles));
        }
        partitions.emplace_back(std::min(a, b), std::max(a, b));
    }
    /*
     * Synchronized screw and affine skins can fold over their global
     * projection. Prove the motion from the actual controls first.
     */
    if (partitions.empty() &&
        (IsSeparatedHelix(shell, epsilon) || IsSeparatedSkin(shell, epsilon))) {
        return bool(MeshPatches(shell, size * .004, shell.vertices_.front()));
    }

    std::vector<FaceHull> hulls(shell.faces_.size());
    for (unsigned i = 0; i < hulls.size(); ++i) {
        if (!Enclose(shell, i, hulls[i], refined, epsilon, work)) {
            return false;
        }
        for (unsigned j = 0; j < i; ++j) {
            if (!NestedWalls(g.surfaces_[j], g.surfaces_[i], 2. * (epsilon + g.gap_)) &&
                !ClosesWall(shell, i, j) && !ClosesWall(shell, j, i) &&
                !Separate(shell, hulls[j], hulls[i], epsilon, work) &&
                std::ranges::find(partitions, glm::uvec2(j, i)) == partitions.end() &&
                !AxialSeparation(shell, i, j, epsilon, work) &&
                !IsFilletMitre(shell, i, j, epsilon) &&
                !InsideProfile(shell, i, j, epsilon, work) &&
                !InsideProfile(shell, j, i, epsilon, work) &&
                !SeparateSkin(shell, i, j, epsilon, work) &&
                !SeparateSeam(shell, i, j, epsilon, work) &&
                !SeparateRuled(g.surfaces_[i], g.surfaces_[j], 4. * (epsilon + g.gap_), work)) {
                return false;
            }
        }
    }
    return bool(MeshPatches(shell, size * .004, shell.vertices_.front()));
}
}

}
