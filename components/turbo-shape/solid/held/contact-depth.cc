/**
 * @file contact-depth.cc
 * @brief Encloses spherical penetration and shallow overlap of rectangular blocks.
 * @details C++20 adaptation of SolidCore query/contact and cad-geom interval. See solid/NOTICE.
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

/**
 * @brief Rounds the upper end of a positive outward interval by one ULP.
 * @param value Finite nonnegative result.
 * @return Adjacent upper endpoint.
 */
double Next(double value) noexcept {
    return std::nextafter(value, std::numeric_limits<double>::infinity());
}

/**
 * @brief Computes the high endpoint of the scaled interval norm, preserving exact zero and unit
 * factors.
 * @param v Displacement.
 * @return Certified length upper bound.
 */
double NormUpper(Point v) noexcept {
    const double scale = std::max({std::abs(v.x), std::abs(v.y), std::abs(v.z)});
    if (scale == 0. || !std::isfinite(scale)) {
        return scale;
    }
    double total = 0.;
    for (int i = 0; i < 3; ++i) {
        const double component = std::abs(v[i]);
        if (component == 0.) {
            continue;
        }
        double square = 1.;
        if (component != scale) {
            const double ratio = scale == 1. ? component : Next(component / scale);
            square             = Next(ratio * ratio);
        }
        total = total == 0. ? square : Next(total + square);
    }
    const double root = Next(std::sqrt(total));
    return scale == 1. ? root : Next(root * scale);
}

/**
 * @brief Widens a scalar endpoint by twice its floating error.
 * @param value Endpoint before widening.
 * @return Positive absolute padding.
 */
double Widen(double value) noexcept {
    return std::abs(value) * 2.3e-16 + 1.e-300;
}

/**
 * @brief Builds the loose face box from the native Euclidean pole coordinates or block vertices.
 * @param shell Immutable boundary.
 * @param box Exact vertex or analytic bounds.
 * @return Expanded bounds used by the reference translation test.
 */
Bounds LooseBox(const Boundary& shell, Bounds box) noexcept {
    if (const auto& geometry = shell.geometry_; geometry && geometry->ball_) {
        const auto* net = geometry->surfaces_.front().ControlNet();
        box.first       = Point(std::numeric_limits<double>::infinity());
        box.second      = -box.first;
        for (const auto h : net->controls_) {
            const auto p = Point(h) / h.w;
            box.first    = glm::min(box.first, p);
            box.second   = glm::max(box.second, p);
        }
    }
    return {box.first - ZoneTolerance(), box.second + ZoneTolerance()};
}

/**
 * @brief Shifts only axes for which subtraction from both operands is exact by Sterbenz's lemma.
 * @param a First body bounds.
 * @param b Second body bounds.
 * @return Shared shift for both operand copies.
 */
Point ExactShift(const Bounds& a, const Bounds& b) noexcept {
    Point shift{};
    for (int i = 0; i < 3; ++i) {
        const double lo = std::min(a.first[i], b.first[i]);
        const double hi = std::max(a.second[i], b.second[i]);
        if (lo > 0. && lo >= 0.5 * hi) {
            shift[i] = lo;
        } else if (hi < 0. && hi <= 0.5 * lo) {
            shift[i] = hi;
        }
    }
    return shift;
}

/**
 * @brief Computes both directed spherical depths and their common absolute error.
 * @param a First world sphere.
 * @param b Second world sphere.
 * @param shift Exact shared shift.
 * @return Certified depth bracket or no finite enclosure.
 */
ContactDepth SphericalDepth(const AxialForm& a, const AxialForm& b, Point shift) noexcept {
    const Point  p        = a.origin_ - shift;
    const Point  q        = b.origin_ - shift;
    const double distance = NormUpper(q - p);
    const double x        = a.radius_;
    const double y        = b.radius_;
    const double depth    = std::max({y - std::abs(distance - x), x - std::abs(distance - y), 0.});
    double       round    = 0.;
    for (const double value : {p.x, p.y, p.z, q.x, q.y, q.z, distance, x, y}) {
        round += Gamma(32) * std::abs(value);
    }
    if (!std::isfinite(depth) || !std::isfinite(round)) {
        return {DepthStatus::UNDECIDED};
    }
    const double lo = depth - round;
    const double hi = depth + round;
    return {DepthStatus::BRACKET, std::max(0., lo - Widen(lo)), hi + Widen(hi)};
}

/**
 * @brief Computes the six plane-domain enclosures of a canonical block in creation order.
 * @param box World block bounds.
 * @param shift Common exact translation.
 * @param axis Slab normal coordinate.
 * @return Padded low and high slab endpoints.
 */
std::pair<double, double> DepthSlab(const Bounds& box, Point shift, int axis) noexcept {
    const Point size = box.second - box.first;
    /*
     * A displaced plane is refitted from the first derivatives of the
     * transformed bilinear net. Keep both products before subtraction.
     */
    Point derivative(1.);
    if (shift != Point{}) {
        for (int i = 0; i < 3; ++i) {
            const double reciprocal = 1. / size[i];
            const double d =
                (box.second[i] - shift[i]) * reciprocal - (box.first[i] - shift[i]) * reciprocal;
            derivative[i] = (d * (1. / std::abs(d))) * std::abs(d);
        }
    }
    double lo = std::numeric_limits<double>::infinity();
    double hi = -lo;
    for (const int normal : {2, 0, 1}) {
        const int u = normal == 0 ? 1 : 0;
        const int v = normal == 2 ? 1 : 2;
        for (const double level : {box.first[normal], box.second[normal]}) {
            Point origin        = box.first - shift;
            origin[normal]      = level - shift[normal];
            const double length = glm::length(origin);
            for (const double s : {0., size[u]}) {
                for (const double t : {0., size[v]}) {
                    const double d = origin[axis] + (axis == u ? s * derivative[u] : 0.) +
                                     (axis == v ? t * derivative[v] : 0.);
                    const double pad = Gamma(32) * (length + s * derivative[u] + t * derivative[v]);
                    lo               = std::min(lo, d - pad - Widen(d - pad));
                    hi               = std::max(hi, d + pad + Widen(d + pad));
                }
            }
        }
    }
    return {lo, hi};
}

/**
 * @brief Accounts for the caller's work in the native query's cancellation polls.
 * @param remaining Caller budget.
 * @param polls Polls in the completed branch.
 * @param result Candidate result.
 * @return Candidate if affordable or a work limit.
 */
ContactDepth Charged(std::size_t& remaining, std::size_t polls, ContactDepth result) noexcept {
    if (remaining < polls) {
        remaining = 0;
        return {DepthStatus::WORK_LIMIT};
    }
    remaining -= polls;
    return result;
}

}

/**
 * @brief Bounds the deepest boundary point without moving either held snapshot.
 * @param other Second checked solid.
 * @param tolerance Positive finite distance in model units.
 * @param remaining Search allowance in cancellation polls.
 * @return Certified enclosure or refusal status.
 */
ContactDepth HeldBody::Penetration(const HeldBody& other, double tolerance, std::size_t& remaining)
    const {
    if (!body_ || !other.body_) {
        return {DepthStatus::INVALID};
    }

    /*
     * Copying the two immutable operands precedes tolerance validation.
     * Unsupported geometry falls back to the caller with the allowance intact.
     */
    constexpr std::size_t kCopies = 2;
    if (!(tolerance > 0.) || !std::isfinite(tolerance)) {
        return Charged(remaining, kCopies, {DepthStatus::INVALID});
    }
    const auto& a     = body_.Shell();
    const auto& b     = other.body_.Shell();
    const auto  ballA = Ball(a);
    const auto  ballB = Ball(b);
    const auto  boxA  = body_.Bounds();
    const auto  boxB  = other.body_.Bounds();
    if (!boxA || !boxB) {
        return {};
    }
    const Point       shift = ExactShift(LooseBox(a, *boxA), LooseBox(b, *boxB));
    const std::size_t faces = a.faces_.size() + b.faces_.size();

    /*
     * Moving the B-reps visits each face and its associated trim records.
     */
    const std::size_t placement = shift == Point{} ? 0 : 8 * faces;
    const std::size_t initial   = kCopies + 1 + faces + placement;
    if (ballA && ballB) {
        return Charged(remaining, initial + faces, SphericalDepth(*ballA, *ballB, shift));
    }
    if (!Detail::IsAxisBox(a, *boxA) || !Detail::IsAxisBox(b, *boxB)) {
        return {};
    }

    /*
     * Each block rejects the sphere test at its first plane. Preparation
     * of one four-line rectangular face consumes 48 polls, normal lookup one.
     * Each axis visits every face of both operands once after its own poll.
     */
    std::size_t polls = initial + 2 + faces * (48 + 1);
    for (const int axis : {2, 0, 1}) {
        polls += 1 + faces;
        if (remaining < polls) {
            return Charged(remaining, polls, {});
        }
        const auto [a0, a1] = DepthSlab(*boxA, shift, axis);
        const auto [b0, b1] = DepthSlab(*boxB, shift, axis);
        const double gap    = std::min(a1 - b0, b1 - a0);
        if (!std::isfinite(gap)) {
            return {};
        }
        const double ceiling = std::max(0., gap + Widen(gap));
        if (ceiling <= tolerance) {
            return Charged(remaining, polls, {DepthStatus::BRACKET, 0., ceiling});
        }
    }
    return {};
}

}
