/**
 * @file skin-separation.cc
 * @brief Separates adjacent section skins whose global convex control hulls overlap.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#include "skin-separation.h"
#include "trim-geometry.h"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <glm/geometric.hpp>

namespace XOS::TS::Solid::Detail {
namespace {
using Point = glm::dvec3;

/**
 * @brief Dehomogenizes a validated positive control.
 * @param p Weighted coordinate.
 * @return Cartesian position.
 */
Point Position(glm::dvec4 p) {
    return Point(p) / p.w;
}

/**
 * @brief Finds the shared V-running boundary from the oriented incidence.
 * @param shell Candidate shell.
 * @param face Wall with the seam on its maximum U side.
 * @param other Wall with the seam on its minimum U side.
 * @return True only for the expected opposing uses.
 */
bool Joined(const Boundary& shell, unsigned face, unsigned other) {
    const auto& g    = *shell.geometry_;
    const auto& loop = shell.loops_[shell.faces_[face].first_];
    for (auto i = loop.first_; i < loop.first_ + loop.size_; ++i) {
        const auto twin = shell.uses_[i].twin_;
        if (g.sides_[i] == 3 && g.sides_[twin] == 2 &&
            shell.uses_[twin].loop_ == shell.faces_[other].first_) {
            return true;
        }
    }
    return false;
}

/**
 * @brief Separates opposite straight generators translated along one common spline.
 * @param a First tensor wall.
 * @param b Second wall with the same longitudinal basis.
 * @param epsilon Minimum spatial resolution.
 * @return True when equal heights require equal parameters and all sections have a gap.
 */
bool Opposed(const Tensor& a, const Tensor& b, double epsilon) {
    if (a.basis_[0].Count() != 2 || b.basis_[0].Count() != 2) {
        return false;
    }
    const auto& x       = a.controls_;
    const auto& y       = b.controls_;
    const auto  origin  = Position(x[0]);
    const auto  tangent = Position(x[1]) - origin;
    auto        normal  = glm::normalize(glm::cross(tangent, Position(y[0]) - origin));
    const auto  across  = glm::normalize(glm::cross(normal, tangent));
    if (glm::dot(normal, Position(x.back()) - origin) < 0.) {
        normal = -normal;
    }

    /*
     * Common row heights and weights make height a strictly increasing
     * function of V alone. The signed gap between opposite generators
     * at the same V is a positive blend of their control-row gaps.
     */
    double previous = 0.;
    for (std::size_t i = 0; i < x.size(); i += 2) {
        const auto p = Position(x[i]), q = Position(x[i + 1]), r = Position(y[i]),
                   s      = Position(y[i + 1]);
        const auto height = glm::dot(normal, p - origin);
        if (!(x[i].w == x[i + 1].w && x[i].w == y[i].w && x[i].w == y[i + 1].w &&
              (i == 0 || height > previous + 16. * epsilon) &&
              std::abs(glm::dot(normal, q - p)) <= epsilon &&
              std::abs(glm::dot(normal, r - p)) <= epsilon &&
              std::abs(glm::dot(normal, s - p)) <= epsilon)) {
            return false;
        }
        const auto gap = std::min(glm::dot(across, r - p), glm::dot(across, s - p)) -
                         std::max(0., glm::dot(across, q - p));
        if (!(gap > 16. * epsilon)) {
            return false;
        }
        previous = height;
    }
    return true;
}

/**
 * @brief Certifies monotone common height and a separating line in every section.
 * @details Separable positive weights and identical seam controls make height a
 * function of V alone on both walls. At fixed V the two control rows are positive
 * combinations of rows separated at their shared endpoint in the same direction.
 * A collapsed final row is allowed only at a common pole.
 * @param a Incoming tensor.
 * @param b Outgoing tensor.
 * @param epsilon Spatial resolution.
 * @return True if only the seam is common to both patches.
 */
bool Separated(const Tensor& a, const Tensor& b, double epsilon) {
    const auto  na = a.basis_[0].Count(), nb = b.basis_[0].Count(), nv = a.basis_[1].Count();
    const auto& x      = a.controls_;
    const auto& y      = b.controls_;
    const auto  origin = Position(x[na - 1]);
    const auto  left = origin - Position(x.front()), right = Position(y[nb - 1]) - origin;
    const auto  across = glm::normalize(glm::normalize(left) + glm::normalize(right));
    auto        normal = glm::normalize(glm::cross(left, right));
    if (glm::dot(normal, Position(x.back()) - origin) < 0.) {
        normal = -normal;
    }
    double prior = 0.;
    for (std::size_t j = 0; j < nv; ++j) {
        const auto p = x[(j + 1) * na - 1], q = y[j * nb];
        const auto seam   = Position(p);
        const auto height = glm::dot(normal, seam - origin);
        const auto pole   = j + 1 == nv && glm::distance(Position(x[j * na]), seam) <= epsilon &&
                          glm::distance(Position(y.back()), seam) <= epsilon;
        if (!(glm::distance(seam, Position(q)) <= epsilon &&
              std::abs(p.w / x[na - 1].w - q.w / y[0].w) <= 1.e-14 * (p.w / x[na - 1].w))) {
            return false;
        }
        if (j && !(height > prior + epsilon ||
                   (pole && nv == 3 && a.basis_[1].Degree() == 2 && height >= prior - epsilon))) {
            return false;
        }
        prior            = height;
        const auto check = [&](const auto& net, std::size_t width, std::size_t edge, double sign) {
            const auto ratio = net[j * width + edge].w / net[edge].w;
            for (std::size_t i = 0; i < width; ++i) {
                const auto c = net[j * width + i];
                const auto d = Position(c) - seam;
                if (!(std::abs(c.w / net[i].w - ratio) <= 1.e-14 * ratio &&
                      std::abs(glm::dot(normal, d)) <= epsilon)) {
                    return false;
                }
                if (pole || i == edge) {
                    if (!(glm::length(d) <= epsilon)) {
                        return false;
                    }
                } else if (!(sign * glm::dot(across, d) > epsilon)) {
                    return false;
                }
            }
            return true;
        };
        if (!check(x, na, na - 1, -1.) || !check(y, nb, 0, 1.)) {
            return false;
        }
    }
    return prior > epsilon;
}
}

/**
 * @brief Recognizes a regular wall formed by quarter ellipses to a common pole.
 * @param net Clamped positive tensor chart.
 * @param epsilon Geometric resolution.
 * @param axes Receives the projected chord, lift direction and transverse direction.
 * @return True if every internal height is a positive scaling of a simple base.
 */
bool DomeAxes(const Tensor& net, double epsilon, std::array<Point, 3>& axes) {
    if (net.basis_[1].Degree() != 2 || net.basis_[1].Count() != 3) {
        return false;
    }
    const auto  n      = net.basis_[0].Count();
    const auto& p      = net.controls_;
    const auto  origin = Position(p[0]), top = Position(p.back());
    const auto  lift   = Position(p[n]) - origin;
    const auto  height = glm::length(lift);
    const auto  chord  = Position(p[n - 1]) - origin;
    if (!(height > epsilon && glm::length(chord) > epsilon)) {
        return false;
    }
    const auto u = glm::normalize(chord), v = lift / height;
    if (!(std::abs(glm::dot(v, top - origin) - height) <= epsilon)) {
        return false;
    }
    for (std::size_t i = 0; i < n; ++i) {
        const auto a = Position(p[i]);
        if (!(std::abs(glm::dot(v, a - origin)) <= epsilon &&
              glm::distance(Position(p[n + i]) - a, lift) <= epsilon &&
              glm::distance(Position(p[2 * n + i]), top) <= epsilon &&
              std::abs(p[n + i].w * std::numbers::sqrt2 / p[i].w - 1.) <= 1.e-14 &&
              std::abs(p[2 * n + i].w / p[i].w - 1.) <= 1.e-14)) {
            return false;
        }
        if (i && !(glm::dot(a - Position(p[i - 1]), u) > epsilon)) {
            return false;
        }
    }
    axes = {u, v, glm::cross(u, v)};
    return true;
}

/**
 * @brief Proves one-sidedness on either side of an interpolated longitudinal seam.
 * @param shell Closed incidence with native isoparametric boundaries.
 * @param first First face.
 * @param second Second face.
 * @param epsilon Model-scale resolution.
 * @param work Remaining control comparisons.
 * @return True only for certified neighbours meeting on their common boundary.
 */
bool SeparateSkin(
    const Boundary& shell,
    unsigned        first,
    unsigned        second,
    double          epsilon,
    std::size_t&    work) {
    const auto& g = *shell.geometry_;
    const auto* a = std::get_if<Tensor>(g.surfaces_[first].Form());
    const auto* b = std::get_if<Tensor>(g.surfaces_[second].Form());
    if (!a || !b || g.Band(first) || g.Band(second) || g.gap_ > epsilon ||
        a->controls_.size() + b->controls_.size() > work || a->basis_[1] != b->basis_[1]) {
        return false;
    }
    work -= a->controls_.size() + b->controls_.size();
    if (Joined(shell, first, second)) {
        return Separated(*a, *b, epsilon);
    }
    if (Joined(shell, second, first)) {
        return Separated(*b, *a, epsilon);
    }

    /*
     * Opposite walls of an eccentric dome share only their pole. At each
     * lower height the entire rim undergoes the same positive homothety.
     */
    if (Opposed(*a, *b, epsilon)) {
        return true;
    }
    std::array<Point, 3> x, y;
    if (!DomeAxes(*a, epsilon, x) || !DomeAxes(*b, epsilon, y)) {
        return false;
    }
    const auto& p  = a->controls_;
    const auto& q  = b->controls_;
    const auto  na = a->basis_[0].Count(), nb = b->basis_[0].Count();
    const auto  lift = Position(p[na]) - Position(p.front());
    if (!(glm::distance(lift, Position(q[nb]) - Position(q.front())) <= epsilon &&
          glm::distance(Position(p.back()), Position(q.back())) <= epsilon)) {
        return false;
    }
    const auto& f      = shell.loops_[shell.faces_[first].first_];
    const auto& h      = shell.loops_[shell.faces_[second].first_];
    bool        shared = false;
    for (auto i = f.first_; i < f.first_ + f.size_; ++i) {
        const auto vertex = shell.uses_[i].vertex_;
        if (glm::distance(shell.vertices_[vertex], Position(p.back())) <= epsilon) {
            for (auto j = h.first_; j < h.first_ + h.size_; ++j) {
                shared |= shell.uses_[j].vertex_ == vertex;
            }
        }
    }
    if (!shared) {
        return false;
    }
    const auto origin = Position(p[0]);
    const auto dir =
        glm::normalize((Position(q[0]) - origin) + (Position(q[nb - 1]) - Position(p[na - 1])));
    double bound = 0.;
    for (std::size_t i = 1; i < na; ++i) {
        bound = std::max(bound, glm::dot(Position(p[i]) - origin, dir));
    }
    for (std::size_t i = 0; i < nb; ++i) {
        if (!(glm::dot(Position(q[i]) - origin, dir) > bound + epsilon)) {
            return false;
        }
    }
    return true;
}

}
