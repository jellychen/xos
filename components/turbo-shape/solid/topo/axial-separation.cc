/**
 * @file axial-separation.cc
 * @brief Certifies the radial order of tapered walls and the clearance through shoulders.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#include "axial-separation.h"

#include "solid/surface/revolved-patch.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <numeric>
#include <glm/geometric.hpp>

namespace XOS::TS::Solid::Detail {
namespace {
using Point = glm::dvec3;

/**
 * @brief Retrieves only finite linear-radius patches with longitude along U.
 * @param surface Face chart.
 * @return Axial frame for a rectangular cylinder or cone patch.
 */
const AxialForm* Wall(const Surface& surface) noexcept {
    const auto* net = std::get_if<Tensor>(surface.Form());
    if (!net || net->basis_[1].Count() != 2 || net->basis_[0].Degree() != 2) {
        return nullptr;
    }
    return surface.LinearSupport();
}

/**
 * @brief Reads the base of the first rim even when the longitudinal domain starts away from zero.
 * @param surface Verified wall.
 * @param axis Its analytic support.
 * @return Center at minimum native V.
 */
Point Center(const Surface& surface, const AxialForm& axis) {
    const auto p = std::get<Tensor>(*surface.Form()).controls_.front();
    return axis.origin_ + glm::dot(Point(p) / p.w - axis.origin_, axis.z_) * axis.z_;
}

/**
 * @brief Proves radial order at both ends of the common height interval.
 * @param shell Bound candidate.
 * @param a First face.
 * @param b Second face.
 * @param first First axis.
 * @param second Second axis.
 * @param epsilon Roundoff threshold.
 * @return True if the linear radius difference stays strictly signed except at a shared rim.
 */
bool Ordered(
    const Boundary&  shell,
    unsigned         a,
    unsigned         b,
    const AxialForm& first,
    const AxialForm& second,
    double           epsilon) {
    const auto& g     = *shell.geometry_;
    const auto  d     = Center(g.surfaces_[b], second) - Center(g.surfaces_[a], first);
    const auto  z     = glm::dot(d, first.z_);
    const auto  sense = glm::dot(first.z_, second.z_) < 0. ? -1. : 1.;
    const auto  end   = z + sense * second.height_;
    const auto  lo = std::max(0., std::min(z, end)), hi = std::min(first.height_, std::max(z, end));
    if (!(end != z && hi >= lo - epsilon && glm::length(glm::cross(first.z_, second.z_)) < 1e-13 &&
          glm::length(glm::cross(d, first.z_)) <= epsilon)) {
        return false;
    }
    const auto diff = [&](double h) {
        return std::lerp(first.radius_, first.end_radius_, h / first.height_) -
               std::lerp(second.radius_, second.end_radius_, (h - z) / (end - z));
    };
    const auto x = diff(lo), y = diff(hi);
    const auto margin = 4. * (epsilon + g.gap_) *
                        (1. + std::abs(first.end_radius_ - first.radius_) / first.height_ +
                         std::abs(second.end_radius_ - second.radius_) / second.height_);
    if (std::min(x, y) > margin || std::max(x, y) < -margin) {
        return true;
    }
    if (!(std::max(std::abs(x), std::abs(y)) > margin &&
          std::min(std::abs(x), std::abs(y)) <= epsilon)) {
        return false;
    }
    const auto  level = std::abs(x) < std::abs(y) ? lo : hi;
    const auto& loop  = shell.loops_[shell.faces_[a].first_];
    for (auto id = loop.first_; id < loop.first_ + loop.size_; ++id) {
        const auto twin = shell.uses_[id].twin_;
        if (g.sides_[id] < 2 && g.sides_[twin] < 2 &&
            shell.loops_[shell.uses_[twin].loop_].face_ == b &&
            std::abs(g.sides_[id] * first.height_ - level) <= epsilon) {
            return true;
        }
    }
    return false;
}

/**
 * @brief Separates curved meridians in the common radius-height plane.
 * @details Positive rational weights keep every meridian inside its control hull.
 * A supporting line may coincide with a common rim only at the endpoint of each
 * single span. Interior controls alone cannot put a point on that line.
 * @param shell Checked incidences.
 * @param a First tensor face.
 * @param b Second tensor face.
 * @param epsilon Positional resolution.
 * @param work Remaining control visits.
 * @return True on strict separation or contact restricted to the shared rim.
 */
bool MeridianOrder(
    const Boundary& shell,
    unsigned        a,
    unsigned        b,
    double          epsilon,
    std::size_t&    work) {
    const auto& g = *shell.geometry_;
    const auto& x = g.surfaces_[a];
    const auto& y = g.surfaces_[b];
    const auto* p = std::get_if<Tensor>(x.Form());
    const auto* q = std::get_if<Tensor>(y.Form());
    if (!p || !q) {
        return false;
    }
    const auto cost = 4 * (p->controls_.size() + q->controls_.size());
    if (cost > work) {
        return false;
    }
    work -= cost;
    const auto first = RecognizeRevolution(x), second = RecognizeRevolution(y);
    if (!first || !second) {
        return false;
    }
    const auto& u = first->turn_;
    const auto& v = second->turn_;
    if (glm::length(glm::cross(u.axis_, v.axis_)) > 1e-13 ||
        glm::length(glm::cross(v.origin_ - u.origin_, u.axis_)) > epsilon) {
        return false;
    }
    const auto project = [&](glm::dvec4 h) {
        const auto d = Point(h) / h.w - u.origin_;
        return glm::dvec2{glm::length(glm::cross(d, u.axis_)), glm::dot(d, u.axis_)};
    };
    const auto lhs = u.profile_.Controls(), rhs = v.profile_.Controls();
    const auto direction =
        project(rhs.front()) + project(rhs.back()) - project(lhs.front()) - project(lhs.back());
    const auto test = [&](glm::dvec2 normal) {
        if (!(glm::length(normal) > epsilon)) {
            return false;
        }
        normal = glm::normalize(normal);
        if (glm::dot(direction, normal) < 0.) {
            normal = -normal;
        }
        const auto at   = [&](glm::dvec4 h) { return glm::dot(project(h), normal); };
        auto       high = at(lhs.front()), low = at(rhs.front());
        for (const auto h : lhs) {
            high = std::max(high, at(h));
        }
        for (const auto h : rhs) {
            low = std::min(low, at(h));
        }
        const auto margin = 4. * (epsilon + g.gap_);
        if (low - high > margin) {
            return true;
        }
        if (std::abs(low - high) > epsilon ||
            lhs.size() != p->basis_[u.swap_ ? 1 : 0].Degree() + 1 ||
            rhs.size() != q->basis_[v.swap_ ? 1 : 0].Degree() + 1) {
            return false;
        }
        const auto& loop = shell.loops_[shell.faces_[a].first_];
        for (auto id = loop.first_; id < loop.first_ + loop.size_; ++id) {
            const auto twin = shell.uses_[id].twin_;
            if (shell.loops_[shell.uses_[twin].loop_].face_ != b) {
                continue;
            }
            const auto i = unsigned(g.sides_[id]) - (u.swap_ ? 0u : 2u);
            const auto j = unsigned(g.sides_[twin]) - (v.swap_ ? 0u : 2u);
            if (i < 2 && j < 2 && g.maps_[id].gap_ <= epsilon && g.maps_[twin].gap_ <= epsilon &&
                g.transverse_[id] == glm::dvec2(p->basis_[u.swap_ ? 1 : 0].Range()[i]) &&
                g.transverse_[twin] == glm::dvec2(q->basis_[v.swap_ ? 1 : 0].Range()[j]) &&
                high - at(i ? lhs.back() : lhs.front()) <= epsilon &&
                at(j ? rhs.back() : rhs.front()) - low <= epsilon &&
                high - at(i ? lhs.front() : lhs.back()) > margin &&
                at(j ? rhs.front() : rhs.back()) - low > margin) {
                return true;
            }
        }
        return false;
    };
    return test(direction) || test({1., 0.});
}

/**
 * @brief Bounds the radial extent of a disk or annular sector from its actual trims.
 * @details Every curved side must be a certified rim of a coaxial linear wall.
 * Straight sides have their minimum radius at a clamped orthogonal projection.
 * A full winding around the center forces the lower bound to zero.
 * @param shell Candidate incidence.
 * @param face Plane index.
 * @param center Circle center.
 * @param axis Unit plane normal.
 * @param epsilon Spatial uncertainty.
 * @param work Remaining budget.
 * @return Inner and outer radii, or no result when a trim is unsupported.
 */
std::optional<glm::dvec2> Extent(
    const Boundary& shell,
    unsigned        face,
    Point           center,
    Point           axis,
    double          epsilon,
    std::size_t&    work) {
    const auto& f       = shell.faces_[face];
    const auto& g       = *shell.geometry_;
    double      winding = 0., low = std::numeric_limits<double>::infinity(), high = 0.;
    const auto  turn = [&](Point a, Point b) {
        return std::atan2(glm::dot(axis, glm::cross(a, b)), glm::dot(a, b));
    };
    for (unsigned l = f.first_; l < f.first_ + f.size_; ++l) {
        const auto& loop = shell.loops_[l];
        if (loop.size_ > work) {
            return {};
        }
        work -= loop.size_;
        for (unsigned id = loop.first_; id < loop.first_ + loop.size_; ++id) {
            const auto& u     = shell.uses_[id];
            const auto  a     = shell.vertices_[u.vertex_] - center,
                       b      = shell.vertices_[shell.uses_[u.next_].vertex_] - center;
            const auto& curve = g.curves_[u.edge_];
            high              = std::max(high, glm::length(a));
            if (!curve || curve->Controls().size() == 2) {
                const auto d = b - a;
                const auto p = a + std::clamp(-glm::dot(a, d) / glm::dot(d, d), 0., 1.) * d;
                low          = std::min(low, glm::length(p));
                winding += turn(a, b);
                continue;
            }
            const auto& surface = g.surfaces_[shell.loops_[shell.uses_[u.twin_].loop_].face_];
            const auto* wall    = Wall(surface);
            if (!wall || g.sides_[u.twin_] >= 2 || g.maps_[u.twin_].gap_ > epsilon ||
                g.transverse_[u.twin_] !=
                    glm::dvec2(
                        std::get<Tensor>(*surface.Form()).basis_[1].Range()[g.sides_[u.twin_]]) ||
                glm::length(glm::cross(wall->z_, axis)) > 1e-13 ||
                glm::length(glm::cross(wall->origin_ - center, axis)) > epsilon) {
                return {};
            }
            const auto mid = shell.EdgePoint(u.edge_, .5);
            if (!mid) {
                return {};
            }
            winding += turn(a, *mid - center) + turn(*mid - center, b);
            low = std::min(low, glm::length(a));
        }
    }
    if (!(std::abs(winding) < 1e-8)) {
        low = 0.;
    }
    return glm::dvec2{low, high};
}

/**
 * @brief Proves clearance between two coplanar annular faces by bounded trim radii.
 * @param shell Candidate with certified trim maps.
 * @param a First annular face.
 * @param b Second annular face.
 * @param epsilon Spatial uncertainty.
 * @param work Remaining trim budget.
 * @return True only for strictly separated radial intervals.
 */
bool SeparateRims(
    const Boundary& shell,
    unsigned        a,
    unsigned        b,
    double          epsilon,
    std::size_t&    work) {
    const auto& first  = shell.faces_[a];
    const auto& second = shell.faces_[b];
    if (first.size_ != 2 || second.size_ != 2) {
        return false;
    }
    const auto& g    = *shell.geometry_;
    const auto& use  = shell.uses_[shell.loops_[first.first_].first_];
    const auto* wall = Wall(g.surfaces_[shell.loops_[shell.uses_[use.twin_].loop_].face_]);
    if (!wall) {
        return false;
    }
    const auto normal = glm::cross(first.plane_.du_, first.plane_.dv_);
    const auto other  = glm::cross(second.plane_.du_, second.plane_.dv_);
    if (glm::length(glm::cross(normal, other)) > 1e-13 ||
        std::abs(glm::dot(second.plane_.origin_ - first.plane_.origin_, normal)) > epsilon) {
        return false;
    }
    const auto center =
        wall->origin_ + glm::dot(first.plane_.origin_ - wall->origin_, normal) * normal;
    const auto x      = Extent(shell, a, center, normal, epsilon, work);
    const auto y      = Extent(shell, b, center, normal, epsilon, work);
    const auto margin = 8. * (epsilon + g.gap_);
    return x && y && (x->x > y->y + margin || y->x > x->y + margin);
}

/**
 * @brief Checks that a meridian and an annular sector meet only on their shared radius.
 * @param shell Candidate incidence.
 * @param deck Annular sector.
 * @param cap Meridian face.
 * @param epsilon Distance threshold.
 * @param work Remaining budget.
 * @return True if the cap is on the forward ray and the shared edge covers its radial overlap.
 */
bool Shoulder(
    const Boundary& shell,
    unsigned        deck,
    unsigned        cap,
    double          epsilon,
    std::size_t&    work) {
    const auto& g     = *shell.geometry_;
    const auto& f     = shell.faces_[deck];
    const auto& other = shell.faces_[cap];
    const auto& loop  = shell.loops_[f.first_];
    if (f.size_ != 1 || loop.size_ > work) {
        return false;
    }
    work -= loop.size_;
    const auto axis = glm::cross(f.plane_.du_, f.plane_.dv_);
    const auto n    = glm::cross(other.plane_.du_, other.plane_.dv_);
    if (std::abs(glm::dot(n, axis)) > 1e-13) {
        return false;
    }
    std::optional<Point> center;
    const EdgeUse*       edge = nullptr;
    for (unsigned id = loop.first_; id < loop.first_ + loop.size_; ++id) {
        const auto& u    = shell.uses_[id];
        const auto  mate = shell.loops_[shell.uses_[u.twin_].loop_].face_;
        if (mate == cap && (!g.curves_[u.edge_] || g.curves_[u.edge_]->Controls().size() == 2)) {
            edge = &u;
        }
        if (const auto* wall = Wall(g.surfaces_[mate])) {
            if (glm::length(glm::cross(wall->z_, axis)) > 1e-13) {
                return false;
            }
            center = wall->origin_ + glm::dot(f.plane_.origin_ - wall->origin_, axis) * axis;
        }
    }
    if (!center || !edge) {
        return false;
    }
    const auto a   = shell.vertices_[edge->vertex_] - *center,
               b   = shell.vertices_[shell.uses_[edge->next_].vertex_] - *center;
    const auto ray = glm::normalize(a + b);
    if (!(glm::length(glm::cross(a, ray)) <= epsilon &&
          glm::length(glm::cross(b, ray)) <= epsilon && glm::dot(a, ray) >= -epsilon &&
          glm::dot(b, ray) >= -epsilon)) {
        return false;
    }
    const auto extent = Extent(shell, deck, *center, axis, epsilon, work);
    if (!extent || std::min(glm::length(a), glm::length(b)) > extent->x + epsilon ||
        std::max(glm::length(a), glm::length(b)) < extent->y - epsilon) {
        return false;
    }
    for (unsigned l = other.first_; l < other.first_ + other.size_; ++l) {
        const auto& ring = shell.loops_[l];
        if (ring.size_ > work) {
            return false;
        }
        work -= ring.size_;
        for (unsigned id = ring.first_; id < ring.first_ + ring.size_; ++id) {
            const auto& u = shell.uses_[id];
            if (glm::dot(shell.vertices_[u.vertex_] - *center, ray) < -epsilon) {
                return false;
            }
            if (const auto& curve = g.curves_[u.edge_]) {
                if (curve->Controls().size() > work) {
                    return false;
                }
                work -= curve->Controls().size();
                for (const auto p : curve->Controls()) {
                    if (glm::dot(Point(p) / p.w - *center, ray) < -epsilon) {
                        return false;
                    }
                }
            }
        }
    }
    return true;
}

/**
 * @brief Excludes a circular section of a wall from the material of a planar face.
 * @param shell Bound shell.
 * @param face Planar face.
 * @param surface Other wall.
 * @param wall Analytic placement.
 * @param epsilon Clearance including both trims.
 * @param work Remaining hull work.
 * @return True if the whole face lies inside or outside the wall at its level.
 */
bool ThroughHole(
    const Boundary&  shell,
    unsigned         face,
    const Surface&   surface,
    const AxialForm& wall,
    double           epsilon,
    std::size_t&     work) {
    const auto margin = 4. * (epsilon + shell.geometry_->gap_) *
                        (1. + std::abs(wall.end_radius_ - wall.radius_) / wall.height_);
    const auto& f      = shell.faces_[face];
    const auto  normal = glm::cross(f.plane_.du_, f.plane_.dv_);
    if (!(glm::length(glm::cross(wall.z_, normal)) < 1e-13)) {
        return false;
    }
    const auto base  = Center(surface, wall);
    const auto level = glm::dot(f.plane_.origin_ - base, wall.z_);
    if (level < -margin || level > wall.height_ + margin) {
        return false;
    }
    const auto center = base + level * wall.z_;
    const auto radius =
        std::lerp(wall.radius_, wall.end_radius_, std::clamp(level / wall.height_, 0., 1.));
    if (const auto extent = Extent(shell, face, center, wall.z_, epsilon, work)) {
        return extent->x > radius + 2. * margin || extent->y < radius - 2. * margin;
    }

    // A remote pocket round can invalidate Extent's coaxial-rim hypothesis
    // without moving the bore. Only for a wall passing through the interior
    // level, prove the entire disk misses this plane's trimmed material.
    if (!(level > margin && level < wall.height_ - margin)) {
        return false;
    }
    const auto radial = [&](Point p) {
        auto d = p - center;
        return d - wall.z_ * glm::dot(d, wall.z_);
    };
    const double clearance = radius + 2. * margin;
    double       winding   = 0.;
    // With positive weights the whole span is in its Euclidean control hull.
    // If a half-plane beyond the disk contains the hull and both topological
    // endpoints, replacing this span by its chord preserves the winding.
    const auto outside = [&](Point a, Point b, const Curve* span) {
        auto       chord = b - a;
        const auto size  = glm::dot(chord, chord);
        if (!(size > epsilon * epsilon)) {
            return false;
        }
        const auto closest = a + chord * std::clamp(-glm::dot(a, chord) / size, 0., 1.);
        if (!(glm::length(closest) > clearance)) {
            return false;
        }
        const auto direction = glm::normalize(closest);
        if (!(glm::dot(a, direction) > clearance && glm::dot(b, direction) > clearance)) {
            return false;
        }
        if (span) {
            for (const auto& p : span->Controls()) {
                if (!(p.w > 0. && glm::dot(radial(Point(p) / p.w), direction) > clearance)) {
                    return false;
                }
            }
        }
        winding += std::atan2(glm::dot(wall.z_, glm::cross(a, b)), glm::dot(a, b));
        return true;
    };
    for (unsigned l = f.first_; l < f.first_ + f.size_; ++l) {
        const auto& loop = shell.loops_[l];
        for (unsigned id = loop.first_; id < loop.first_ + loop.size_; ++id) {
            const auto& u     = shell.uses_[id];
            const auto& curve = shell.geometry_->curves_[u.edge_];
            const auto  cost  = curve ? 1 + 4 * curve->Controls().size() : 1;
            if (cost > work) {
                return false;
            }
            work -= cost;
            auto a = radial(shell.vertices_[u.vertex_]);
            auto b = radial(shell.vertices_[shell.uses_[u.next_].vertex_]);
            if (outside(a, b, curve ? &*curve : nullptr)) {
                continue;
            }
            // A half circle needs two separating directions. Keep the split
            // bounded to a short quadratic trim with no parametric gaps.
            if (!curve || curve->Space().Degree() != 2 || curve->Controls().size() > 5) {
                return false;
            }
            const auto range  = curve->Space().Range();
            const auto mid    = std::midpoint(range.x, range.y);
            auto       halves = curve->Split(mid);
            auto       point  = curve->Point(mid);
            if (!halves || !point) {
                return false;
            }
            if (shell.edges_[u.edge_].x != id) {
                std::swap(halves->first, halves->second);
            }
            auto m = radial(*point);
            if (!outside(a, m, &halves->first) || !outside(m, b, &halves->second)) {
                return false;
            }
        }
    }
    return std::abs(winding) < 1.e-8;
}
}

/**
 * @brief Evaluates the coaxial fallback after the cheap hull tests.
 * @param shell Bound shell.
 * @param a First face.
 * @param b Second face.
 * @param epsilon Roundoff clearance.
 * @param work Remaining geometric work.
 * @return Whether the face interiors are separated.
 */
bool AxialSeparation(
    const Boundary& shell,
    unsigned        a,
    unsigned        b,
    double          epsilon,
    std::size_t&    work) {
    const auto& g      = *shell.geometry_;
    const auto& x      = g.surfaces_[a];
    const auto& y      = g.surfaces_[b];
    const auto* first  = Wall(x);
    const auto* second = Wall(y);
    if (std::get_if<PlaneForm>(x.Form()) && std::get_if<PlaneForm>(y.Form())) {
        return SeparateRims(shell, a, b, epsilon, work) || Shoulder(shell, a, b, epsilon, work) ||
               Shoulder(shell, b, a, epsilon, work);
    }
    if (first && second) {
        return Ordered(shell, a, b, *first, *second, epsilon);
    }
    if (first && std::get_if<PlaneForm>(y.Form())) {
        return ThroughHole(shell, b, x, *first, epsilon, work);
    }
    if (second && std::get_if<PlaneForm>(x.Form())) {
        return ThroughHole(shell, a, y, *second, epsilon, work);
    }
    return MeridianOrder(shell, a, b, epsilon, work);
}
}
