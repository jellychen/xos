/**
 * @file spiral.cc
 * @brief Bounds derivatives in the rotating polar frame of a cone.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#include "spiral.h"

#include "hermite.h"
#include "uv-bounds.h"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <numeric>

namespace XOS::TS::Solid::Detail {
namespace {

using I    = RimInterval;
using Pair = std::array<I, 2>;
using UV   = glm::dvec2;

/**
 * @brief Computes a magnitude upper bound.
 * @param x Enclosed scalar.
 * @return Largest endpoint magnitude.
 */
double Magnitude(I x) noexcept {
    return std::max(std::abs(x.lo_), std::abs(x.hi_));
}

/**
 * @brief Encloses a unit vector by reducing the quadrant and bounding a Taylor remainder.
 * @param angle Radians.
 * @return Cosine and sine intervals or no value when reduction is unsafe.
 */
std::optional<Pair> Unit(I angle) noexcept {
    constexpr double kHalfPi = .5 * std::numbers::pi;
    const double     q       = std::round(std::midpoint(angle.lo_, angle.hi_) / kHalfPi);
    if (!angle.Valid() || !(std::abs(q) <= 0x1p52)) {
        return {};
    }
    const auto x = angle - I::At(q) * I::Out(kHalfPi, kHalfPi);
    if (!x.Valid() || Magnitude(x) > 1.5) {
        return {};
    }
    /*
     * After quadrant reduction the terms decrease from the quadratic
     * term onwards. The first omitted term bounds the alternating tail.
     * Enclosing the coefficients once avoids division at each endpoint.
     */
    static const auto reciprocal = [] {
        std::array<I, 26> values;
        values[0] = I::At(1.);
        for (unsigned i = 1; i < values.size(); ++i) {
            values[i] = values[i - 1] / I::At(i);
        }
        return values;
    }();
    const auto square = x.Square();
    I          s{0., reciprocal[25].hi_}, c{0., reciprocal[24].hi_};
    for (int i = 22; i >= 0; i -= 2) {
        s = reciprocal[i + 1] - s * square;
        c = reciprocal[i] - c * square;
    }
    s               = x * s;
    const auto zero = I::At(0.);
    switch (static_cast<long long>(q) & 3) {
    case 0:  return Pair{c, s};
    case 1:  return Pair{zero - s, c};
    case 2:  return Pair{zero - c, zero - s};
    default: return Pair{s, zero - c};
    }
}

/**
 * @brief Bounds the Euclidean length of two components.
 * @param x First component.
 * @param y Second component.
 * @return Outward rounded norm.
 */
double Norm(I x, I y) noexcept {
    return I::Up(std::sqrt((x.Square() + y.Square()).hi_));
}

/**
 * @brief Centers a point box and retains the farthest corner distance.
 * @param x First coordinate.
 * @param y Second coordinate.
 * @return Midpoint and enclosure radius.
 */
std::pair<UV, double> Center(I x, I y) noexcept {
    const UV p(std::midpoint(x.lo_, x.hi_), std::midpoint(y.lo_, y.hi_));
    return {p, Norm(x - I::At(p.x), y - I::At(p.y))};
}

/**
 * @brief Caches an endpoint jet and the radius of each numerical enclosure.
 */
struct Node {
    UV     point_, rate_;
    double point_error_, rate_error_;
};

/**
 * @brief Encloses the polar map and all cubic errors within one native knot span.
 */
class Spiral {
public:

    /**
     * @brief Stores the chart, rational input and target for one ordered traversal.
     * @param chart Cone chart.
     * @param curve Parameter spline.
     * @param target Maximum positional error.
     */
    Spiral(const SheetChart& chart, const Curve& curve, double target) noexcept
        : chart_(chart), curve_(curve), target_(target) {
    }

    /**
     * @brief Initializes the angular and radial interval factors.
     * @return Whether the angle excludes a flat or vertical generator.
     */
    bool Initialize() noexcept {
        const auto direction = Unit(I::At(chart_.HalfAngle()));
        if (!direction || (*direction)[0].lo_ <= 0.) {
            return false;
        }
        sine_        = (*direction)[1];
        absolute_    = chart_.HalfAngle() > 0. ? sine_ : I::At(0.) - sine_;
        tangent_     = sine_ / (*direction)[0];
        tangent_.lo_ = std::min(tangent_.lo_, chart_.Slope());
        tangent_.hi_ = std::max(tangent_.hi_, chart_.Slope());
        offset_      = I::At(chart_.Depth()) * (*direction)[0];
        if (!(absolute_.lo_ > 0. && tangent_.Valid() && offset_.Valid())) {
            return false;
        }
        slope_ = tangent_ / absolute_;
        return slope_.Valid();
    }

    /**
     * @brief Processes a nonempty knot cell without mixing derivatives across a repeated knot.
     * @param cell Native span index.
     * @param output Accepted pieces in traversal order.
     * @return Reason for refusing any part of the span.
     */
    DevelopError Append(std::size_t cell, std::vector<FlatSpan>& output) {
        cell_               = cell;
        const auto&  basis  = curve_.Space();
        const auto   knots  = basis.Knots();
        const auto   degree = basis.Degree();
        const auto   poles  = curve_.Controls();
        const double a = knots[cell], b = knots[cell + 1];
        const auto   left = Endpoint(a), right = Endpoint(b);
        if (!left || !right) {
            return DevelopError::NOT_CERTIFIED;
        }
        hull_ = {std::numeric_limits<double>::infinity(), -std::numeric_limits<double>::infinity()};
        for (std::size_t i = cell - degree; i <= cell; ++i) {
            const auto p = poles[i];
            const auto v = p.w == 1. ? I::At(p.y) : I::At(p.y) / I::At(p.w);
            hull_.lo_    = std::min(hull_.lo_, v.lo_);
            hull_.hi_    = std::max(hull_.hi_, v.hi_);
        }
        return Split(a, b, *left, *right, 0, output);
    }

private:

    /**
     * @brief Computes polar distance from the apex at the stored offset.
     * @param height Axial coordinates.
     * @return Enclosed slant radius.
     */
    I Radius(I height) const noexcept {
        return (I::At(chart_.Radius()) + height * tangent_ + offset_) / absolute_;
    }

    /**
     * @brief Evaluates both Cartesian position and tangent at a subinterval endpoint.
     * @param t Native parameter.
     * @return Enclosed endpoint jet.
     */
    std::optional<Node> Endpoint(double t) const noexcept {
        const auto jet = EncloseUV(curve_, cell_, I::At(t), 1);
        if (!jet) {
            return {};
        }
        const auto unit = Unit(I::At(0.) - (*jet)[0][0] * sine_);
        if (!unit) {
            return {};
        }
        const auto [c, s]  = *unit;
        const auto radius  = Radius((*jet)[0][1]);
        const auto dr      = (*jet)[1][1] * slope_,
                   angular = radius * (I::At(0.) - (*jet)[1][0] * sine_);
        const auto [p, pe] = Center(radius * c, radius * s);
        const auto [d, de] = Center(dr * c - angular * s, dr * s + angular * c);
        if (!std::isfinite(pe) || !std::isfinite(de)) {
            return {};
        }
        return Node{p, d, pe, de};
    }

    /**
     * @brief Encloses the fourth derivative in a rotating orthonormal polar frame.
     * @param d Interval derivatives of the UV curve.
     * @return Magnitude bound in the flat.
     */
    double Fourth(const UVBounds& d) const noexcept {
        const auto zero = I::At(0.);
        const auto p = zero - d[1][0] * sine_, q = zero - d[2][0] * sine_,
                   r = zero - d[3][0] * sine_, s = zero - d[4][0] * sine_;
        const auto a = Radius(d[0][1]), b = I::At(4.) * d[1][1] * slope_,
                   c = I::At(6.) * d[2][1] * slope_, e = I::At(4.) * d[3][1] * slope_;
        const auto real = a * (p * p * p * p - I::At(4.) * p * r - I::At(3.) * q * q) -
                          b * I::At(3.) * p * q - c * p * p + d[4][1] * slope_;
        const auto imag = a * (s - I::At(6.) * p * p * q) + b * (r - p * p * p) + c * q + e * p;
        if (!real.Valid() || !imag.Valid()) {
            return std::numeric_limits<double>::infinity();
        }
        return Norm(real, imag);
    }

    /**
     * @brief Includes both endpoint enclosures and floating point control construction.
     * @param a Start parameter.
     * @param b End parameter.
     * @param left Initial jet.
     * @param right Final jet.
     * @param fourth Fourth derivative magnitude.
     * @return Error allowance for the complete cubic.
     */
    static double
    Error(double a, double b, const Node& left, const Node& right, double fourth) noexcept {
        const auto       h       = I::At(b) - I::At(a);
        const auto       hermite = h * h * h * h * I::At(fourth) / I::At(384.);
        constexpr double kUnit   = 43. * .5 * std::numeric_limits<double>::epsilon();
        const auto       scale   = [](UV x, UV y) {
            return std::max({std::abs(x.x), std::abs(x.y), std::abs(y.x), std::abs(y.y)});
        };
        const auto floor =
            I::At(kUnit / (1. - kUnit)) *
            (I::At(scale(left.point_, right.point_)) + h * I::At(scale(left.rate_, right.rate_)));
        const auto rate = h * I::At(.25 * std::max(left.rate_error_, right.rate_error_));
        return (hermite + I::At(std::max(left.point_error_, right.point_error_)) + rate + floor)
            .hi_;
    }

    /**
     * @brief Subdivides only when a span cannot yet be bounded, sharing midpoint jets.
     * @param a Start parameter.
     * @param b End parameter.
     * @param left Initial jet.
     * @param right Final jet.
     * @param depth Number of bisections.
     * @param output Accepted pieces.
     * @return First unresolved failure or success.
     */
    DevelopError Split(
        double                 a,
        double                 b,
        const Node&            left,
        const Node&            right,
        unsigned               depth,
        std::vector<FlatSpan>& output) {
        const auto jet  = EncloseUV(curve_, cell_, {a, b}, 4);
        bool       apex = false;
        if (jet) {
            const auto   height = (*jet)[0][1];
            const double lo = std::max(hull_.lo_, height.lo_), hi = std::min(hull_.hi_, height.hi_);
            if (!(lo <= hi)) {
                return DevelopError::NOT_CERTIFIED;
            }
            const double near = chart_.HalfAngle() > 0. ? lo : hi,
                         far  = chart_.HalfAngle() > 0. ? hi : lo;
            if (!chart_.Point({0., far})) {
                return DevelopError::APEX;
            }
            apex = !chart_.Point({0., near});
            if (!apex) {
                const double bound = Error(a, b, left, right, Fourth(*jet));
                if (std::isfinite(bound) && bound >= 0. && bound <= target_) {
                    output.push_back({
                        {a, b},
                        HermiteCubic(left.point_, left.rate_, right.point_, right.rate_, b - a),
                        bound
                    });
                    return DevelopError::NONE;
                }
            }
        }
        const double middle = std::midpoint(a, b);
        if (depth >= 10 || !(middle > a && middle < b)) {
            return apex ? DevelopError::APEX : DevelopError::NOT_CERTIFIED;
        }
        const auto mid = Endpoint(middle);
        if (!mid) {
            return DevelopError::NOT_CERTIFIED;
        }
        const auto status = Split(a, middle, left, *mid, depth + 1, output);
        if (status != DevelopError::NONE) {
            return status;
        }
        return Split(middle, b, *mid, right, depth + 1, output);
    }

    const SheetChart& chart_;
    const Curve&      curve_;
    double            target_;
    std::size_t       cell_ = 0;
    I                 sine_{}, absolute_{}, tangent_{}, slope_{}, offset_{}, hull_{};
};

}

/**
 * @brief Lays out one spline on a cone in increasing native parameter order.
 * @param chart Neutral cone chart.
 * @param curve Valid positive UV curve.
 * @param target Absolute error limit.
 * @param output Destination cleared on failure.
 * @return First unresolved interval status.
 */
DevelopError DevelopSpiral(
    const SheetChart&      chart,
    const Curve&           curve,
    double                 target,
    std::vector<FlatSpan>& output) {
    Spiral spiral(chart, curve, target);
    output.clear();
    if (!spiral.Initialize()) {
        return DevelopError::HALF_ANGLE;
    }
    const auto& basis = curve.Space();
    const auto  knots = basis.Knots();
    for (std::size_t i = basis.Degree(); i < basis.Count(); ++i) {
        if (knots[i] < knots[i + 1]) {
            const auto status = spiral.Append(i, output);
            if (status != DevelopError::NONE) {
                output.clear();
                return status;
            }
        }
    }
    return DevelopError::NONE;
}

}
