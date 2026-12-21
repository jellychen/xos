/**
 * @file affine-audit.cc
 * @brief Proves affine sweep separation using bounds on the entire parameter interval.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#include "affine-audit.h"
#include "sweep-profile.h"

#include <algorithm>
#include <cmath>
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
