/**
 * @file body-contact.cc
 * @brief Decides certified contact and disjoint interiors of immutable solids.
 * @details C++20 specialization of SolidCore contact and planar_disjoint. See solid/NOTICE.
 */

#include "held-body.h"
#include "contact-support.h"

#include <algorithm>
#include <cmath>
#include <glm/common.hpp>
#include <glm/geometric.hpp>

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

namespace XOS::TS::Solid {

namespace {
using namespace Detail::Contact;
using Verdict = ContactVerdict;

/**
 * @brief Computes the diagonal scale used for separating-plane proofs.
 * @param a First world bounds.
 * @param b Second world bounds.
 * @return Union diagonal with a unit floor.
 */
double UnionScale(const Bounds& a, const Bounds& b) noexcept {
    return std::max(1., glm::length(glm::max(a.second, b.second) - glm::min(a.first, b.first)));
}

/**
 * @brief Computes the widened distance between two rectangular pieces.
 * @param a First piece bounds.
 * @param b Second piece bounds.
 * @return Conservative lower bound.
 */
double Lower(const Bounds& a, const Bounds& b) noexcept {
    double sum = 0.;
    for (int i = 0; i < 3; ++i) {
        const double x0         = a.first[i];
        const double x1         = a.second[i];
        const double y0         = b.first[i];
        const double y1         = b.second[i];
        const double separation = std::max({y0 - x1, x0 - y1, 0.});
        const double size       = std::abs(x0) + std::abs(x1) + std::abs(y0) + std::abs(y1);
        const double gap        = std::max(0., separation - Gamma(1) * size);
        sum += gap * gap;
    }
    return std::sqrt(sum) * (1. - Gamma(5));
}

/**
 * @brief Bounds a boundary witness pair using the rounding margin of distance_up.
 * @param p First boundary point.
 * @param q Second boundary point.
 * @return Upper distance bound.
 */
double Upper(Point p, Point q) noexcept {
    const double size = std::abs(p.x) + std::abs(p.y) + std::abs(p.z) + std::abs(q.x) +
                        std::abs(q.y) + std::abs(q.z);
    return glm::length(p - q) * (1. + Gamma(5)) + Gamma(5) * size;
}

/**
 * @brief Projects the two spherical supports alternately, retaining the closest certified witness.
 * @param a First sphere.
 * @param b Second sphere.
 * @param seed Midpoint on the first surface patch.
 * @return Smallest outward-rounded distance from the six projection pairs.
 */
double SphereWitness(const AxialForm& a, const AxialForm& b, Point seed) noexcept {
    double upper = std::numeric_limits<double>::infinity();
    for (int step = 0; step < 6; ++step) {
        const auto   delta  = seed - b.origin_;
        const double length = glm::length(delta);
        if (!(length > 0.)) {
            break;
        }
        const auto   q        = b.origin_ + (delta / length) * b.radius_;
        const auto   back     = q - a.origin_;
        const double distance = glm::length(back);
        if (!(distance > 0.)) {
            break;
        }
        seed  = a.origin_ + (back / distance) * a.radius_;
        upper = std::min(upper, Upper(seed, q));
    }
    return upper;
}

/**
 * @brief Uses the witness-axis support interval and sphere patch centers to decide contact.
 * @param a First sphere.
 * @param b Second sphere.
 * @param shell First boundary with its full two-pole chart.
 * @param tolerance Requested distance.
 * @return Proved answer or an unresolved contact.
 */
Verdict SphereContact(
    const AxialForm& a,
    const AxialForm& b,
    const Boundary&  shell,
    double           tolerance) noexcept {
    const Point  offset   = b.origin_ - a.origin_;
    const double distance = glm::length(offset);
    const double error = Gamma(32) * (glm::length(a.origin_) + glm::length(b.origin_) + distance +
                                      a.radius_ + b.radius_);
    if (!std::isfinite(error)) {
        return Verdict::UNDECIDED;
    }
    if (distance - a.radius_ - b.radius_ - error > tolerance) {
        return Verdict::NO;
    }
    if (std::abs(a.radius_ - b.radius_) - distance - error > tolerance) {
        return Verdict::YES;
    }

    /*
     * For an axial contact the two extreme points are already fixed
     * points of alternating projection, including an exact tangency.
     */
    if (distance > 0.) {
        const auto n = offset / distance;
        const auto p = a.origin_ + a.radius_ * n;
        const auto q = b.origin_ - b.radius_ * n;
        if (Upper(p, q) + error <= tolerance) {
            return Verdict::YES;
        }
        if (distance - a.radius_ - b.radius_ >= tolerance - error) {
            return Verdict::UNDECIDED;
        }
    }
    /*
     * The canonical two-pole chart consists of four by two quadratics.
     * Follow the best witnessed cell through its four children. A failed
     * witness search never serves as a separation proof.
     */
    double     best = std::numeric_limits<double>::infinity();
    glm::dvec2 mid{}, step{.25, .5}, origin{};
    for (unsigned level = 0; level < 48; ++level) {
        const unsigned width = level == 0 ? 4 : 2;
        for (unsigned v = 0; v < 2; ++v) {
            for (unsigned u = 0; u < width; ++u) {
                const auto uv    = origin + step * glm::dvec2(u + .5, v + .5);
                const auto point = shell.FacePoint(0, uv);
                if (!point) {
                    return Verdict::UNDECIDED;
                }
                const auto upper = SphereWitness(a, b, *point);
                if (upper + error <= tolerance) {
                    return Verdict::YES;
                }
                if (upper < best) {
                    best = upper;
                    mid  = uv;
                }
            }
        }
        if (!std::isfinite(best)) {
            break;
        }
        origin = mid - step * .5;
        step *= .5;
        best = std::numeric_limits<double>::infinity();
    }
    return Verdict::UNDECIDED;
}

/**
 * @brief Reads one axis-aligned face of the block as its exact trim rectangle.
 * @param box Block corners.
 * @param side Face index with the high and low sides paired.
 * @return Possibly flat rectangle bounds.
 */
Bounds Rectangle(Bounds box, int side) noexcept {
    const int axis = side / 2;
    if (side % 2) {
        box.first[axis] = box.second[axis];
    } else {
        box.second[axis] = box.first[axis];
    }
    return box;
}

/**
 * @brief Tests a point strictly inside a rectangular boundary with guaranteed clearance.
 * @param p Candidate point.
 * @param box Block corners.
 * @param clear Minimum distance to its boundary.
 * @return True for a strict material witness.
 */
bool Inside(Point p, const Bounds& box, double clear) noexcept {
    for (int i = 0; i < 3; ++i) {
        if (!(p[i] - box.first[i] > clear && box.second[i] - p[i] > clear)) {
            return false;
        }
    }
    return true;
}

/**
 * @brief Classifies one inner shell by a clear face center once its boundary is separated.
 * @param inner Shell being classified.
 * @param outer Test solid.
 * @return Interior, exterior or undecided when all six centers are too close.
 */
Verdict PointIn(const Bounds& inner, const Bounds& outer) noexcept {
    constexpr double kClear = 2. * ZoneTolerance();
    for (int i = 0; i < 6; ++i) {
        const auto  face = Rectangle(inner, i);
        const Point p    = 0.5 * (face.first + face.second);
        if (Inside(p, outer, kClear)) {
            return Verdict::YES;
        }
        if (Lower({p, p}, outer) > kClear) {
            return Verdict::NO;
        }
    }
    return Verdict::UNDECIDED;
}

/**
 * @brief Uses all 36 rectangular piece pairs, then classifies separated boundaries.
 * @param a First block.
 * @param b Second block.
 * @param tolerance Requested contact distance.
 * @return Contact verdict, including an unresolved bracket at a rounding tie.
 */
Verdict BlockContact(const Bounds& a, const Bounds& b, double tolerance) noexcept {
    bool open = false;
    for (int i = 0; i < 6; ++i) {
        const auto  x    = Rectangle(a, i);
        const Point seed = 0.5 * (x.first + x.second);
        for (int j = 0; j < 6; ++j) {
            const auto y = Rectangle(b, j);
            if (Lower(x, y) > tolerance) {
                continue;
            }
            /*
             * On aligned rectangles both closest-point projections are
             * coordinate clamps. The first round is already a fixed point.
             */
            const Point q = glm::clamp(seed, y.first, y.second);
            const Point p = glm::clamp(q, x.first, x.second);
            if (Upper(p, q) <= tolerance) {
                return Verdict::YES;
            }
            open = true;
        }
    }
    if (open) {
        return Verdict::UNDECIDED;
    }
    const Verdict x = PointIn(a, b);
    const Verdict y = PointIn(b, a);
    if (x == Verdict::YES || y == Verdict::YES) {
        return Verdict::YES;
    }
    return x == Verdict::NO && y == Verdict::NO ? Verdict::NO : Verdict::UNDECIDED;
}

/**
 * @brief Tests vertices and edge subsegments split by the opposite block's face planes.
 * @param shell Source vertices and straight edges.
 * @param box Opposite block.
 * @param eps Strict interior threshold.
 * @return True for a proven overlap witness.
 */
bool EdgeWitness(const Boundary& shell, const Bounds& box, double eps) noexcept {
    for (const auto p : shell.vertices_) {
        if (Inside(p, box, eps)) {
            return true;
        }
    }
    for (const auto edge : shell.edges_) {
        Point        p    = shell.vertices_[shell.uses_[edge.x].vertex_];
        const Point  q    = shell.vertices_[shell.uses_[edge.y].vertex_];
        const int    axis = p.x != q.x ? 0 : (p.y != q.y ? 1 : 2);
        const double lo   = std::max(std::min(p[axis], q[axis]), box.first[axis]);
        const double hi   = std::min(std::max(p[axis], q[axis]), box.second[axis]);
        if (lo < hi) {
            p[axis] = lo + 0.5 * (hi - lo);
            if (Inside(p, box, eps)) {
                return true;
            }
        }
    }
    return false;
}

/**
 * @brief Proves coplanar patch, transverse face crossing or face-interior overlap on blocks.
 * @param a First block.
 * @param b Second block.
 * @param eps Planar classification distance.
 * @return True for a positive material witness.
 */
bool FaceWitness(const Bounds& a, const Bounds& b, double eps) noexcept {
    const Point span = glm::min(a.second, b.second) - glm::max(a.first, b.first);
    for (int i = 0; i < 3; ++i) {
        const int j = (i + 1) % 3;
        const int k = (i + 2) % 3;
        if (span[j] > eps && span[k] > eps &&
            (std::abs(a.first[i] - b.first[i]) <= eps ||
             std::abs(a.second[i] - b.second[i]) <= eps)) {
            return true;
        }
    }
    for (int i = 0; i < 6; ++i) {
        const auto x = Rectangle(a, i);
        if (Inside(0.5 * (x.first + x.second), b, eps)) {
            return true;
        }
        for (int j = 0; j < 6; ++j) {
            const int u = i / 2;
            const int v = j / 2;
            if (u == v || span[3 - u - v] <= eps) {
                continue;
            }
            const auto y = Rectangle(b, j);
            if (x.first[u] - b.first[u] > eps && b.second[u] - x.first[u] > eps &&
                y.first[v] - a.first[v] > eps && a.second[v] - y.first[v] > eps) {
                return true;
            }
        }
    }
    return false;
}

}

/**
 * @brief Tests the exact-box rejection before the rectangular boundary bracket.
 * @param other Second checked solid.
 * @param tolerance Finite positive contact distance.
 * @return Certified verdict or refusal reason.
 */
ContactVerdict HeldBody::Meets(const HeldBody& other, double tolerance) const {
    if (!body_ || !other.body_ || !(tolerance > 0.) || !std::isfinite(tolerance)) {
        return Verdict::INVALID;
    }
    const auto a = body_.Bounds();
    const auto b = other.body_.Bounds();
    if (!a || !b) {
        return Verdict::UNSUPPORTED;
    }
    const double margin = tolerance + UniformTolerance() + other.UniformTolerance();
    for (int i = 0; i < 3; ++i) {
        if (a->second[i] < b->first[i] - margin || b->second[i] < a->first[i] - margin) {
            return Verdict::NO;
        }
    }
    if (Detail::IsAxisBox(body_.Shell(), *a) && Detail::IsAxisBox(other.body_.Shell(), *b)) {
        return BlockContact(*a, *b, tolerance);
    }
    const auto x = Ball(body_.Shell());
    const auto y = Ball(other.body_.Shell());
    if (x && y) {
        const auto result = SphereContact(*x, *y, body_.Shell(), tolerance);
        return result == Verdict::UNDECIDED ? SphereContact(*y, *x, other.body_.Shell(), tolerance)
                                            : result;
    }
    return Verdict::UNSUPPORTED;
}

/**
 * @brief Tests certified separation before looking for strict planar overlap witnesses.
 * @param other Second checked solid.
 * @return Whether the two material interiors are disjoint.
 */
ContactVerdict HeldBody::InteriorsDisjoint(const HeldBody& other) const {
    if (!body_ || !other.body_) {
        return Verdict::INVALID;
    }
    const auto a = body_.Bounds();
    const auto b = other.body_.Bounds();
    if (!a || !b) {
        return Verdict::UNSUPPORTED;
    }
    const double scale = UnionScale(*a, *b);
    if (!std::isfinite(scale)) {
        return Verdict::UNDECIDED;
    }
    const double margin = 4. * ZoneTolerance() + Gamma(8) * scale;
    for (int i = 0; i < 3; ++i) {
        if (a->second[i] + margin < b->first[i] || b->second[i] + margin < a->first[i]) {
            return Verdict::YES;
        }
    }
    const auto& x = body_.Shell();
    const auto& y = other.body_.Shell();
    if (!Detail::IsAxisBox(x, *a) || !Detail::IsAxisBox(y, *b)) {
        const auto first  = Ball(x);
        const auto second = Ball(y);
        if (first && second) {
            return SphereContact(*first, *second, x, 1.e-9) == Verdict::NO ? Verdict::YES
                                                                           : Verdict::UNDECIDED;
        }
        return CylinderSeparation(body_, other.body_, *a, *b, scale);
    }
    if (BlockContact(*a, *b, 1.e-9) == Verdict::NO) {
        return Verdict::YES;
    }
    for (int i = 0; i < 3; ++i) {
        if (a->second[i] <= b->first[i] || b->second[i] <= a->first[i]) {
            return Verdict::YES;
        }
    }
    const double eps = 1.e-9 * scale;
    if (EdgeWitness(x, *b, eps) || EdgeWitness(y, *a, eps) || FaceWitness(*a, *b, eps) ||
        FaceWitness(*b, *a, eps)) {
        return Verdict::NO;
    }
    return Verdict::UNDECIDED;
}

}
