/**
 * @file ellipse-arc.cc
 * @brief Recovers directed ellipse geometry and maps native spline parameters to angles.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

#include "ellipse-arc.h"

#include "drawing-angle.h"
#include "ellipse-number.h"

#include <bit>
#include <cstdint>
#include <cmath>
#include <numbers>
#include <glm/geometric.hpp>

namespace XOS::TS::Solid {

namespace {

/**
 * @brief Evaluates the positive weight's half angle using the Sun msun rational approximation.
 * @param w Elliptic weight strictly between zero and one.
 * @return Half angle in radians.
 */
double HalfAngle(double w) noexcept {
    const double         z = w < .5 ? w * w : (1. - w) * .5;
    constexpr std::array kP{
        1.66666666666666657415e-01,
        -3.25565818622400915405e-01,
        2.01212532134862925881e-01,
        -4.00555345006794114027e-02,
        7.91534994289814532176e-04,
        3.47933107596021167570e-05};
    constexpr std::array kQ{
        1.,
        -2.40339491173441421878,
        2.02094576023350569471,
        -6.88283971605453293030e-01,
        7.70381505559019352791e-02};
    const auto evaluate = [z](const auto& coefficients) {
        double value = coefficients.back();
        for (auto i = coefficients.size() - 1; i > 0; --i) {
            value = coefficients[i - 1] + z * value;
        }
        return value;
    };
    const double correction = z * evaluate(kP) / evaluate(kQ);
    if (w < .5) {
        return std::numbers::pi * .5 - (w - (0x1.1a62633145c07p-54 - w * correction));
    }
    const double root = std::sqrt(z);
    const double high =
        std::bit_cast<double>(std::bit_cast<std::uint64_t>(root) & 0xffffffff00000000ULL);
    const double tail = (z - high * high) / (root + high);
    return 2. * (high + (correction * root + tail));
}

/**
 * @brief Checks local displacements against bounded world-space reconstructions.
 * @param a Start coordinate.
 * @param apex Middle control coordinate.
 * @param b End coordinate.
 * @param factor Squared weight divided by its complement.
 * @param center Result center displacement relative to the middle control.
 * @param left Result first axis numerator.
 * @param right Result second axis numerator.
 * @return False if the working precision cannot prove the local offsets.
 */
bool LocalAxis(
    double  a,
    double  apex,
    double  b,
    double  factor,
    double& center,
    double& left,
    double& right) noexcept {
    using N         = Detail::EllipseNumber;
    const double da = a - apex, db = b - apex, sum = da + db, mid = .5 * sum,
                 product = -mid * factor;
    center               = mid - product;
    left                 = mid - center;
    right                = db - mid;
    const auto   r       = N::Radius;
    const auto   add = N::Add, mul = N::Scale;
    const double midError     = add(mul(add(add(r(da), r(db)), r(sum)), .5), r(mid));
    const double productError = add(mul(midError, factor), r(product));
    const double centerError  = add(add(midError, productError), r(center));
    const double leftLimit    = add(add(midError, centerError), r(left)),
                 rightLimit   = add(add(r(db), midError), r(right));
    const auto offset = N{apex} - (N{a} + N{b}).Half(), halfChord = (N{b} - N{a}).Half();
    return (offset * N{factor} - N{left}).Fits(leftLimit) &&
           (halfChord - N{right}).Fits(rightLimit);
}

/**
 * @brief Tests a planar displacement after ellipse extraction.
 * @param v Candidate coordinate.
 * @return True for finite components.
 */
bool FinitePair(glm::dvec2 v) noexcept {
    return std::isfinite(v.x) && std::isfinite(v.y);
}
}

/**
 * @brief Recognizes an elliptic rational quadratic with unit endpoint weights.
 * @param a Start point.
 * @param apex Middle control.
 * @param b End point.
 * @param weight Positive middle weight strictly below one.
 * @return Oriented ellipse arc or no result for a singular or nonelliptic control net.
 */
std::optional<EllipseArc>
ConicEllipseArc(glm::dvec2 a, glm::dvec2 apex, glm::dvec2 b, double weight) noexcept {
    if (!(weight > 1.e-9 && weight < 1. - 1.e-6)) {
        return {};
    }
    const double factor = weight * weight / (1. - weight * weight);
    glm::dvec2   offset, left, right;
    for (int i = 0; i < 2; ++i) {
        if (!LocalAxis(a[i], apex[i], b[i], factor, offset[i], left[i], right[i])) {
            return {};
        }
    }
    const auto center = apex + offset;
    const auto alpha  = HalfAngle(weight);
    const auto u = left / weight, v = right / Detail::DrawingDirection(alpha).y;
    const auto determinant = u.x * v.y - u.y * v.x;
    if (!FinitePair(center) || !std::isfinite(determinant) || std::abs(determinant) < 1.e-18) {
        return {};
    }

    const double cross = 2. * glm::dot(u, v), difference = glm::dot(u, u) - glm::dot(v, v);
    if (!std::isfinite(cross) || !std::isfinite(difference)) {
        return {};
    }
    const auto rotation = .5 * Detail::DrawingAngle({difference, cross});
    const auto unit     = Detail::DrawingDirection(rotation);
    const auto major = u * unit.x + v * unit.y, minor = v * unit.x - u * unit.y;
    const auto size = Detail::DrawingLength(major);
    if (!(size > 1.e-12)) {
        return {};
    }
    const auto ratio = Detail::DrawingLength(minor) / size;
    if (!(ratio > 0. && ratio <= 1.)) {
        return {};
    }
    const auto sign = major.x * minor.y - major.y * minor.x > 0. ? 1. : -1.;
    return EllipseArc{center, major, ratio, sign * (-alpha - rotation), sign * (alpha - rotation)};
}

/**
 * @brief Converts a native spline trim to increasing angle bounds of its ellipse label.
 * @param native Spline parameterization of the ellipse.
 * @param interval Native ordered parameter range.
 * @param frame Orthonormal frame of the ellipse.
 * @param radii Positive radii along the frame axes.
 * @return Unwrapped radian interval, one turn for coincident ends, or no value on failure.
 */
std::optional<glm::dvec2> EllipseInterval(
    const Curve&     native,
    glm::dvec2       interval,
    const PlaneForm& frame,
    glm::dvec2       radii) noexcept {
    const auto domain = native.Space().Range();
    if (!(domain.x <= interval.x && interval.x <= interval.y && interval.y <= domain.y &&
          radii.x > 0. && radii.y > 0. && FinitePair(radii))) {
        return {};
    }
    constexpr double kTurn = 2. * std::numbers::pi;
    glm::dvec2       angles{};
    for (int i = 0; i < 2; ++i) {
        const auto p = native.Point(interval[i]);
        if (!p) {
            return {};
        }
        const auto       v = *p - frame.origin_;
        const glm::dvec2 q(glm::dot(v, frame.du_) / radii.x, glm::dot(v, frame.dv_) / radii.y);
        if (!FinitePair(q) || !(std::abs(glm::length(q) - 1.) <= 1.e-8) ||
            !(std::abs(glm::dot(v, glm::cross(frame.du_, frame.dv_))) <= 1.e-5)) {
            return {};
        }
        const auto angle = std::atan2(q.y, q.x);
        angles[i]        = angle < 0. ? angle + kTurn : angle;
    }
    if (angles.y < angles.x) {
        angles.y += kTurn;
    }
    if (angles.y - angles.x <= 1.e-12) {
        angles.y = angles.x + kTurn;
    }
    return angles;
}

}
