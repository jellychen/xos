/**
 * @file affine-audit.cc
 * @brief Proves affine sweep separation using bounds on the entire parameter interval.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#include "affine-audit.h"
#include "sweep-profile.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>
#include <glm/geometric.hpp>

namespace XOS::TS::Solid::Detail {

namespace {

using Point = glm::dvec3;

/**
 * @brief Projects a positive weight control onto its spatial position.
 * @param p Homogeneous control.
 * @return Cartesian point.
 */
Point Position(glm::dvec4 p) {
    return Point(p) / p.w;
}

/**
 * @brief Collects the synchronized side walls in inlet profile order.
 * @param shell Bounded candidate.
 * @param inlet Face at the lower V boundary.
 * @param outlet Face at the upper V boundary.
 * @param walls Receives one natural wall for each inlet side.
 * @param epsilon Model resolution.
 * @return True for a simple profile swept between exactly two planar ends.
 */
bool Walls(
    const Boundary&             shell,
    unsigned                    inlet,
    unsigned                    outlet,
    std::vector<const Tensor*>& walls,
    double                      epsilon) {
    const auto&            g     = *shell.geometry_;
    const auto&            plane = std::get<PlaneForm>(*g.surfaces_[inlet].Form());
    std::vector<SweepRail> rails;
    if (!ReadSweepProfile(shell, inlet, plane, 3, rails, epsilon) ||
        rails.size() + 2 != shell.faces_.size()) {
        return false;
    }
    std::vector<bool> seen(shell.faces_.size());
    walls.reserve(rails.size());
    for (const auto& rail : rails) {
        const auto  edge  = rail.edge_;
        const auto& loop  = shell.loops_[shell.uses_[edge].loop_];
        const auto  face  = loop.face_;
        const auto* net   = std::get_if<Tensor>(g.surfaces_[face].Form());
        const auto  right = shell.uses_[edge].next_;
        const auto  upper = shell.uses_[right].next_;
        if (!net || seen[face] || g.reversed_[face] || g.Band(face) || loop.size_ != 4 ||
            g.sides_[right] != 3 || g.sides_[upper] != 1 ||
            shell.uses_[shell.uses_[right].twin_].next_ != rails[rail.next_].edge_ ||
            shell.loops_[shell.uses_[shell.uses_[upper].twin_].loop_].face_ != outlet ||
            (!walls.empty() && net->basis_[1] != walls.front()->basis_[1])) {
            return false;
        }
        seen[face] = true;
        walls.push_back(net);
    }
    return !walls.empty();
}

/**
 * @brief Checks a single affine section law across every control column.
 * @param walls Synchronized natural walls.
 * @param axis Unit normal of the first section.
 * @param epsilon Spatial resolution.
 * @return True if every section plane strictly separates earlier and later material.
 */
bool Ordered(std::span<const Tensor* const> walls, Point axis, double epsilon) {
    const auto count = walls.front()->basis_[1].Count();
    const auto pole  = [](const Tensor* wall, unsigned j) {
        return Position(wall->controls_[j * wall->basis_[0].Count()]);
    };
    const auto height = [&](Point v) { return glm::dot(v, axis); };
    const auto origin = pole(walls.front(), 0);
    const auto a      = *std::ranges::max_element(
        walls, {}, [&](const Tensor* w) { return glm::distance(origin, pole(w, 0)); });
    const auto u   = pole(a, 0) - origin;
    const auto b   = *std::ranges::max_element(walls, {}, [&](const Tensor* w) {
        return std::abs(height(glm::cross(u, pole(w, 0) - origin)));
    });
    const auto v   = pole(b, 0) - origin;
    const auto det = height(glm::cross(u, v));
    if (!(std::abs(det) > 64. * epsilon * glm::length(u))) {
        return false;
    }

    /*
     * Each normal is a positive combination of U_i x V_j where the
     * two cubic basis functions overlap. Bound their common cone about
     * the inlet normal. This remains local even through several twists.
     */
    double slope = 0.;
    for (unsigned i = 0; i < count; ++i) {
        const auto x = pole(a, i) - pole(walls.front(), i);
        for (unsigned j = i > 3 ? i - 3 : 0; j < count && j <= i + 3; ++j) {
            const auto y = pole(b, j) - pole(walls.front(), j);
            const auto n = glm::cross(x, y) / det;
            const auto h = height(n);
            if (!(h > 1.e-8 &&
                  h * std::abs(det) > 64. * epsilon * (glm::length(x) + glm::length(y)))) {
                return false;
            }
            slope = std::max(slope, glm::length(n - h * axis) / h);
        }
    }

    /*
     * A common polynomial V basis makes the trajectory at any fixed
     * profile point a convex blend of the control columns. Every column
     * advances through every section plane, so each plane intersects
     * the swept solid only in its own affine image of the input region.
     */
    for (const auto* wall : walls) {
        const auto width = wall->basis_[0].Count();
        for (unsigned k = 0; k < width; ++k) {
            const auto first    = wall->controls_[k];
            const auto delta    = Position(first) - origin;
            const auto x        = height(glm::cross(delta, v)) / det;
            const auto y        = height(glm::cross(u, delta)) / det;
            auto       previous = Position(first);
            for (unsigned j = 0; j < count; ++j) {
                const auto p      = wall->controls_[j * width + k];
                const auto base   = pole(walls.front(), j);
                const auto target = base + x * (pole(a, j) - base) + y * (pole(b, j) - base);
                if (!(std::abs(p.w / first.w - 1.) <= 1.e-13 &&
                      glm::distance(Position(p), target) <= epsilon)) {
                    return false;
                }
                const auto diff    = target - previous;
                const auto advance = height(diff);
                if (j && !(advance > slope * glm::length(diff - advance * axis) +
                                         16. * epsilon * (1. + slope))) {
                    return false;
                }
                previous = target;
            }
        }
    }
    return true;
}

/**
 * @brief Checks the topology and knot multiplicities of a complete two-span half wall.
 * @param shell Reconstructed and bound shell.
 * @param face Wall index in a paired outer or inner cycle.
 * @return Verified net or null for a different trim arrangement.
 */
const Tensor* HalfWall(const Boundary& shell, unsigned face) noexcept {
    const auto& g    = *shell.geometry_;
    const auto& wall = shell.faces_[face];
    const auto* net  = g.surfaces_[face].ControlNet();
    if (!net || g.Band(face) || wall.size_ != 1 || net->basis_[0].Degree() != 2 ||
        net->basis_[1].Degree() != 1 || net->basis_[0].Count() != 5 ||
        net->basis_[1].Count() != 2) {
        return nullptr;
    }
    const auto  knots = net->basis_[0].Knots();
    const auto& ring  = shell.loops_[wall.first_];
    if (!net->basis_[0].IsClamped() || !net->basis_[1].IsClamped() ||
        !(knots[2] < knots[3] && knots[3] == knots[4] && knots[4] < knots[5]) || ring.size_ != 4) {
        return nullptr;
    }
    unsigned mask = 0;
    for (unsigned j = 0; j < 4; ++j) {
        const auto  id    = ring.first_ + j;
        const auto  mate  = shell.uses_[id].twin_;
        const auto& other = shell.uses_[mate];
        const auto  side  = g.sides_[id];
        if (side > 3) {
            return nullptr;
        }
        mask |= 1u << side;
        if (side < 2) {
            if (other.loop_ != shell.faces_[side].first_ + (face - 2) / 2) {
                return nullptr;
            }
        } else if (
            shell.loops_[other.loop_].face_ != (face ^ 1u) || g.sides_[mate] != (side ^ 1u)) {
            return nullptr;
        }
    }
    return mask == 15 ? net : nullptr;
}

/**
 * @brief Tests all five weighted controls against one affine image of two rational quarter arcs.
 * @param net Half wall with a linear axial basis.
 * @param end Zero for the lower row, one for the upper row.
 * @param center Common ellipse center.
 * @param x First radius vector.
 * @param y Second radius vector.
 * @param epsilon Geometric resolution.
 * @return True for the same positive quadratic arc throughout the row.
 */
bool MatchesRim(
    const Tensor& net,
    unsigned      end,
    Point         center,
    Point         x,
    Point         y,
    double        epsilon) noexcept {
    const std::array offsets{x, x + y, y, y - x, -x};
    for (unsigned i = 0; i < 5; ++i) {
        const auto   h      = net.controls_[end * 5 + i];
        const double weight = (i % 2) ? std::numbers::sqrt2 * .5 : 1.;
        if (h.w != weight || !(glm::distance(Position(h), center + offsets[i]) <= epsilon)) {
            return false;
        }
    }
    return true;
}

/**
 * @brief Certifies the complete affine image of a two-chart frustum with an optional concentric
 * bore.
 * @param shell Candidate after edge, side and manifold checks.
 * @param epsilon Geometric resolution.
 * @return True when the two independent radius vectors stay separated at every height.
 */
bool EllipticWalls(const Boundary& shell, double epsilon) noexcept {
    const auto  count = shell.faces_.size();
    const auto& g     = *shell.geometry_;
    if ((count != 4 && count != 6) || g.surfaces_[2].LinearSupport() ||
        !(g.gap_ <= epsilon && g.uncertainty_ <= epsilon)) {
        return false;
    }
    for (unsigned end = 0; end < 2; ++end) {
        const auto& cap   = shell.faces_[end];
        const auto* plane = std::get_if<PlaneForm>(g.surfaces_[end].Form());
        if (!plane || cap.size_ != (count - 2) / 2) {
            return false;
        }
        for (unsigned i = 0; i < cap.size_; ++i) {
            if (shell.loops_[cap.first_ + i].size_ != 2) {
                return false;
            }
        }
    }
    std::array<const Tensor*, 4> walls{};
    for (unsigned face = 2; face < count; ++face) {
        walls[face - 2]     = HalfWall(shell, face);
        const bool reversed = bool(g.reversed_[2]) != (face >= 4);
        if (!walls[face - 2] || bool(g.reversed_[face]) != reversed) {
            return false;
        }
    }
    const auto&  base   = walls[0]->controls_;
    const auto   origin = .5 * (Position(base[0]) + Position(base[4]));
    const auto   x = Position(base[0]) - origin, y = Position(base[2]) - origin;
    const auto   normal   = glm::cross(x, y);
    const double altitude = glm::length(normal) / (glm::length(x) + glm::length(y));
    const auto   top      = .5 * (Position(base[5]) + Position(base[9]));
    const double depth    = glm::dot(top - origin, normal) / glm::length(normal);
    if (!(altitude > 128. * epsilon && (g.reversed_[2] ? -depth : depth) > 128. * epsilon)) {
        return false;
    }
    for (unsigned end = 0; end < 2; ++end) {
        const auto& plane     = std::get<PlaneForm>(*g.surfaces_[end].Form());
        const auto  direction = glm::cross(plane.du_, plane.dv_);
        const auto  axis      = top - origin;
        const auto  outward   = g.reversed_[end] ? -direction : direction;
        if (!(glm::dot(outward, end ? axis : -axis) > 0.)) {
            return false;
        }
    }
    /*
     * Both end rows share the same positive weights. At every intermediate V
     * the two radii therefore share one linearly interpolated positive scale.
     * Strict containment at both ends certifies the complete bore.
     */
    for (unsigned end = 0; end < 2; ++end) {
        const auto center = end ? top : origin;
        double     outer  = 0.;
        for (unsigned i = 0; i < count - 2; i += 2) {
            const auto delta = Position(walls[i]->controls_[5 * end]) - center;
            const auto scale = glm::dot(delta, x) / glm::dot(x, x);
            if (!(scale * altitude > 128. * epsilon) ||
                (i && !((outer - scale) * altitude > 128. * epsilon)) ||
                !MatchesRim(*walls[i], end, center, scale * x, scale * y, epsilon) ||
                !MatchesRim(*walls[i + 1], end, center, -scale * x, -scale * y, epsilon)) {
                return false;
            }
            outer = scale;
        }
    }
    return true;
}

}

/**
 * @brief Proves that parallel or turning affine sections of a skin cannot overlap.
 * @param shell Bounded shell with paired edge maps.
 * @param epsilon Spatial resolution.
 * @return True if all cross sections are regular and strictly ordered.
 */
bool IsSeparatedSkin(const Boundary& shell, double epsilon) {
    const auto& g     = *shell.geometry_;
    const auto  count = unsigned(shell.faces_.size());
    if (EllipticWalls(shell, epsilon)) {
        return true;
    }
    if (count < 5 || g.gap_ > epsilon) {
        return false;
    }
    unsigned inlet = count, outlet = count;
    for (unsigned i = 0; i < count; ++i) {
        const auto* form = g.surfaces_[i].Form();
        if (const auto* net = std::get_if<Tensor>(form)) {
            if (net->basis_[1].Degree() != 3 || !net->basis_[1].IsClamped()) {
                return false;
            }
        } else if (std::get_if<PlaneForm>(form)) {
            auto& end = g.reversed_[i] ? inlet : outlet;
            if (end != count) {
                return false;
            }
            end = i;
        } else {
            return false;
        }
    }
    std::vector<const Tensor*> walls;
    if (inlet == count || outlet == count || !Walls(shell, inlet, outlet, walls, epsilon)) {
        return false;
    }
    const auto& plane = std::get<PlaneForm>(*g.surfaces_[inlet].Form());
    return Ordered(walls, glm::cross(plane.du_, plane.dv_), epsilon);
}
}
