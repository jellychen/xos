/**
 * @file fillet-separation.cc
 * @brief Identifies the unique positive branch of two orthogonal cylindrical trims.
 */

#include "fillet-separation.h"
#include "wall-trim.h"

#include <algorithm>
#include <cmath>
#include <glm/geometric.hpp>

namespace XOS::TS::Solid::Detail {

namespace {

/**
 * @brief Removes the axial component in the cylinder's own coordinate frame.
 * @param wall Verified circular support.
 * @param point World position.
 * @return Radius vector in model units.
 */
glm::dvec3 Radial(const AxialForm& wall, glm::dvec3 point) {
    const auto d = point - wall.origin_;
    return d - glm::dot(d, wall.z_) * wall.z_;
}

/**
 * @brief Checks that the profile covers precisely the required positive quadrant.
 * @param shell Bound profiles with strictly monotone angular trims.
 * @param face Face index.
 * @param wall Circular support.
 * @param normal Common outward radius direction.
 * @param side Other cylinder axis.
 * @param epsilon Spatial roundoff allowance.
 * @return True for a complete quarter rim and two straight rails.
 */
bool Quarter(
    const Boundary&  shell,
    unsigned         face,
    const AxialForm& wall,
    glm::dvec3       normal,
    glm::dvec3       side,
    double           epsilon) {
    const auto& loop  = shell.loops_[shell.faces_[face].first_];
    const auto& g     = *shell.geometry_;
    unsigned    bases = 0, rails = 0;
    for (unsigned i = loop.first_; i < loop.first_ + loop.size_; ++i) {
        if (g.sides_[i] == kProfileBase) {
            const auto& use = shell.uses_[i];
            const auto  a   = Radial(wall, shell.vertices_[use.vertex_]);
            const auto  b   = Radial(wall, shell.vertices_[shell.uses_[use.next_].vertex_]);
            const auto  x = wall.radius_ * normal, y = wall.radius_ * side;
            if (!((glm::distance(a, x) <= epsilon && glm::distance(b, y) <= epsilon) ||
                  (glm::distance(a, y) <= epsilon && glm::distance(b, x) <= epsilon))) {
                return false;
            }
            ++bases;
        } else if (g.sides_[i] == kProfileRise) {
            ++rails;
        } else if (g.sides_[i] != kProfileArc) {
            return false;
        }
    }
    return bases == 1 && rails == 2;
}

}

bool IsFilletMitre(const Boundary& shell, unsigned first, unsigned second, double epsilon) {
    const auto& g     = *shell.geometry_;
    const auto* large = std::get_if<AxialForm>(g.surfaces_[first].Form());
    const auto* small = std::get_if<AxialForm>(g.surfaces_[second].Form());
    if (!large || !small || !g.surfaces_[first].LinearSupport() ||
        !g.surfaces_[second].LinearSupport() || large->radius_ != large->end_radius_ ||
        small->radius_ != small->end_radius_ || g.reversed_[first] || g.reversed_[second] ||
        shell.faces_[first].size_ != 1 || shell.faces_[second].size_ != 1 ||
        std::abs(glm::dot(large->z_, small->z_)) > 1.e-12) {
        return false;
    }
    if (large->radius_ < small->radius_) {
        std::swap(large, small);
        std::swap(first, second);
    }
    const auto  big = large->radius_, little = small->radius_;
    const auto& a = shell.loops_[shell.faces_[first].first_];
    const auto& b = shell.loops_[shell.faces_[second].first_];
    if (a.size_ != 5 || b.size_ != 4 || !(big > little && little > 8. * epsilon)) {
        return false;
    }

    /*
     * A single cubic must exhaust the upper angular range of the smaller wall.
     * BindProfile certifies its radial error over every Bezier interval on both walls.
     */
    unsigned shared = b.first_ + b.size_;
    for (unsigned i = b.first_; i < b.first_ + b.size_; ++i) {
        const auto& use = shell.uses_[i];
        if (shell.loops_[shell.uses_[use.twin_].loop_].face_ != first) {
            continue;
        }
        if (shared != b.first_ + b.size_ || g.sides_[i] != kProfileArc ||
            g.sides_[use.twin_] != kProfileArc || g.maps_[i].gap_ > 4.e-5 ||
            g.maps_[use.twin_].gap_ > 4.e-5 || g.curves_[use.edge_]->Space().Degree() != 3) {
            return false;
        }
        shared = i;
    }
    if (shared == b.first_ + b.size_) {
        return false;
    }
    const auto& use     = shell.uses_[shared];
    auto        contact = shell.vertices_[use.vertex_];
    auto        split   = shell.vertices_[shell.uses_[use.next_].vertex_];
    if (glm::dot(split - contact, large->z_) < 0.) {
        std::swap(contact, split);
    }
    const auto normal = Radial(*large, contact) / big;
    if (std::abs(glm::length(normal) - 1.) * big > epsilon ||
        glm::distance(Radial(*small, contact), little * normal) > epsilon ||
        !Quarter(shell, first, *large, normal, small->z_, epsilon) ||
        !Quarter(shell, second, *small, normal, large->z_, epsilon)) {
        return false;
    }

    /*
     * At depth d below the common tangent plane both lateral coordinates
     * are nonnegative. The cylinder equations fix them to sqrt(d*(2R-d))
     * and sqrt(d*(2r-d)). The short quadrant ends at d=r, so no second
     * branch can reach either trim. The remaining circular edge lies beyond it.
     */
    const auto side = contact + little * large->z_;
    const auto expected =
        side + std::sqrt(little * (2. * big - little)) * small->z_ - little * normal;
    if (glm::distance(expected, split) > epsilon) {
        return false;
    }
    const auto end = side + big * (small->z_ - normal);
    for (unsigned i = a.first_; i < a.first_ + a.size_; ++i) {
        if (g.sides_[i] != kProfileArc || i == use.twin_) {
            continue;
        }
        const auto& arc = shell.uses_[i];
        const auto  u   = shell.vertices_[arc.vertex_],
                   v    = shell.vertices_[shell.uses_[arc.next_].vertex_];
        return g.curves_[arc.edge_]->Space().Degree() == 2 &&
               ((glm::distance(u, split) <= epsilon && glm::distance(v, end) <= epsilon) ||
                (glm::distance(v, split) <= epsilon && glm::distance(u, end) <= epsilon));
    }
    return false;
}

}
