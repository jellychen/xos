/**
 * @file dxf-bulge.cc
 * @brief Certifies signed bulges and bounds continuous polylines with directed rounding.
 * @details C++20 adaptation of SolidCore path conversion. See solid/NOTICE.
 */

#include "dxf-conversion.h"

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstdint>
#include <limits>

namespace XOS::TS::Solid {

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

namespace {
using Point = glm::dvec2;

/**
 * @brief Adjacent binary64 above a rounded result.
 * @param x Rounded value.
 * @return Upper neighbour.
 */
double Up(double x) noexcept {
    return std::nextafter(x, INFINITY);
}

/**
 * @brief Adjacent binary64 below a rounded result.
 * @param x Rounded value.
 * @return Lower neighbour.
 */
double Down(double x) noexcept {
    return std::nextafter(x, -INFINITY);
}

/**
 * @brief Checks that scaling has not lost a nonzero exponent.
 * @param x Operand or result.
 * @return True for zero and normal numbers.
 */
bool Normal(double x) noexcept {
    return x == 0. || std::isnormal(x);
}

/**
 * @brief Detects exact binary scaling.
 * @param x Candidate factor.
 * @return True for signed normal powers of two.
 */
bool Power(double x) noexcept {
    return std::isnormal(x) &&
           (std::bit_cast<std::uint64_t>(x) & ((std::uint64_t{1} << 52) - 1)) == 0;
}

/**
 * @brief Outward interval for either conservative bounds or tight support residuals.
 */
template <bool Tight>
struct Range {
    /**
     * @brief Lower and upper endpoints, with NaN marking invalid arithmetic.
     */
    double lo_, hi_;

    /**
     * @brief Encloses an exact input.
     * @param x Stored value.
     * @return Singleton or failed interval.
     */
    static Range Exact(double x) noexcept {
        return Checked(x, x);
    }

    /**
     * @brief Screens arithmetic before any min or max can hide an invalid endpoint.
     * @param lo Lower endpoint.
     * @param hi Upper endpoint.
     * @return Admissible enclosure or failed interval.
     */
    static Range Checked(double lo, double hi) noexcept {
        if (!std::isfinite(lo) || !std::isfinite(hi) || lo > hi ||
            (!Tight && (!Normal(lo) || !Normal(hi)))) {
            return {NAN, NAN};
        }
        return {lo, hi};
    }

    /**
     * @brief Rounds both ways unless a reliable residual supplies the direction.
     * @param x Rounded value.
     * @param e Signed residual.
     * @param exact True for an error-free zero tail.
     * @return Enclosing interval.
     */
    static Range Widen(double x, double e = 0., bool exact = false) noexcept {
        if constexpr (!Tight) {
            return std::isnormal(x) ? Checked(Down(x), Up(x)) : Range{NAN, NAN};
        }
        if (e == 0. && !exact) {
            return Checked(Down(x), Up(x));
        }
        return Checked(e < 0. ? Down(x) : x, e > 0. ? Up(x) : x);
    }

    /**
     * @brief Accumulates one pair of endpoints.
     * @param x Augend.
     * @param y Addend.
     * @return Rounded endpoint interval.
     */
    static Range Sum(double x, double y) noexcept {
        if (x == 0. || y == 0. || x == -y) {
            return Exact(x + y);
        }
        const double s = x + y, t = s - x;
        return Widen(s, (x - (s - t)) + (y - t), true);
    }

    /**
     * @brief Encloses one product.
     * @param x First operand.
     * @param y Second operand.
     * @return Rounded product.
     */
    static Range Product(double x, double y) noexcept {
        const double p = x * y;
        if (x == 0. || y == 0. || std::abs(x) == 1. || std::abs(y) == 1. ||
            (Tight && std::isnormal(p) &&
             ((Power(x) && std::isnormal(y)) || (Power(y) && std::isnormal(x))))) {
            return Exact(p);
        }
        return Widen(p, std::fma(x, y, -p));
    }

    /**
     * @brief Encloses one quotient.
     * @param x Dividend.
     * @param y Nonzero divisor, positive in tight mode.
     * @return Rounded quotient.
     */
    static Range Divide(double x, double y) noexcept {
        const double q = x / y;
        if (x == 0. || std::abs(y) == 1. ||
            (Tight && (std::abs(x) == y || (Power(y) && std::isnormal(x) && std::isnormal(q))))) {
            return Exact(q);
        }
        return Widen(q, std::fma(-q, y, x));
    }

    /**
     * @brief Adds corresponding bounds.
     * @param b Other interval.
     * @return Enclosed sum.
     */
    Range operator+(Range b) const noexcept {
        return Checked(Sum(lo_, b.lo_).lo_, Sum(hi_, b.hi_).hi_);
    }

    /**
     * @brief Reverses the subtrahend endpoints.
     * @param b Other interval.
     * @return Enclosed difference.
     */
    Range operator-(Range b) const noexcept {
        return *this + Range{-b.hi_, -b.lo_};
    }

    /**
     * @brief Combines endpoints for a nonmonotone binary operation.
     * @param b Other interval.
     * @param op Product or quotient enclosure.
     * @return Hull over every endpoint pair.
     */
    template <class Operation>
    Range Combine(Range b, Operation op) const noexcept {
        Range hull{INFINITY, -INFINITY};
        for (double x : {lo_, hi_}) {
            for (double y : {b.lo_, b.hi_}) {
                const auto value = op(x, y);
                if (!(value.lo_ <= value.hi_)) {
                    return value;
                }
                hull.lo_ = std::min(hull.lo_, value.lo_);
                hull.hi_ = std::max(hull.hi_, value.hi_);
            }
        }
        return hull;
    }

    /**
     * @brief Computes a product hull.
     * @param b Second factor.
     * @return Enclosed product.
     */
    Range operator*(Range b) const noexcept {
        return Combine(b, Product);
    }

    /**
     * @brief Divides only by intervals separated from zero.
     * @param b Divisor.
     * @return Enclosure or failed interval.
     */
    Range operator/(Range b) const noexcept {
        if (!(b.lo_ > 0. || b.hi_ < 0.)) {
            return {NAN, NAN};
        }
        return Combine(b, Divide);
    }

    /**
     * @brief Bounds the absolute value.
     * @return Nonnegative hull.
     */
    Range Abs() const noexcept {
        return Checked(
            lo_ <= 0. && hi_ >= 0. ? 0. : std::min(std::abs(lo_), std::abs(hi_)),
            std::max(std::abs(lo_), std::abs(hi_)));
    }

    /**
     * @brief Tests a residual against a symmetric interval.
     * @param limit Allowed magnitude.
     * @return True if the complete interval fits.
     */
    bool Fits(double limit) const noexcept {
        return std::isnormal(limit) && lo_ >= -limit && hi_ <= limit;
    }
};

/**
 * @brief Bounds the full supporting circle, using the L1 upper radius.
 * @param a Departure.
 * @param b Arrival.
 * @param bulge Signed nonzero bulge.
 * @return Conservative enclosure or no value on range failure.
 */
std::optional<DxfBounds> Support(Point a, Point b, double bulge) noexcept {
    const auto exact = Range<false>::Exact;
    const auto x = exact(a.x), y = exact(a.y), u = exact(b.x), v = exact(b.y), w = exact(bulge);
    const auto divisor = exact(4.) * w, dx = (u - x) / divisor, dy = (v - y) / divisor;
    const auto square = w * w, factor = exact(1.) - square;
    const auto cx     = x / exact(2.) + u / exact(2.) - dy * factor,
               cy     = y / exact(2.) + v / exact(2.) + dx * factor;
    const auto radius = exact(((dx.Abs() + dy.Abs()) * (exact(1.) + square)).hi_);
    const auto left = cx - radius, right = cx + radius, bottom = cy - radius, top = cy + radius;
    if (!(radius.lo_ > 0. && left.lo_ <= right.hi_ && bottom.lo_ <= top.hi_)) {
        return {};
    }
    return DxfBounds{
        { left.lo_, bottom.lo_},
        {right.hi_,    top.hi_}
    };
}

/**
 * @brief Lowers a nonnegative sum.
 * @param a First bound.
 * @param b Second bound.
 * @return Lower estimate.
 */
double Add(double a, double b) noexcept {
    return a == 0. || b == 0. ? a + b : Down(a + b);
}

/**
 * @brief Lowers a nonnegative product.
 * @param a First bound.
 * @param b Second bound.
 * @return Lower estimate.
 */
double Mul(double a, double b) noexcept {
    return a == 0. || b == 0. ? 0. : Down(a * b);
}

/**
 * @brief Bounds accumulated rounding from below.
 * @param n Number of rounded operations.
 * @return Lower relative error factor.
 */
double Gamma(double n) noexcept {
    const auto unit = Mul(n, std::numeric_limits<double>::epsilon() * .5);
    return Down(unit / Up(1. - unit));
}

/**
 * @brief Rejects underflow of a product before residual evaluation.
 * @param a First factor.
 * @param b Second factor.
 * @return Product or invalid sentinel.
 */
double Product(double a, double b) noexcept {
    return a == 0. || b == 0. ? 0. : std::isnormal(a * b) ? a * b : NAN;
}

/**
 * @brief Takes the componentwise maximum magnitude.
 * @param p Planar displacement.
 * @return Infinity norm.
 */
double Norm(Point p) noexcept {
    return std::max(std::abs(p.x), std::abs(p.y));
}
}

namespace Detail {
/**
 * @brief Certifies that a bulge preserves the original circle support.
 * @param a Departure point.
 * @param b Arrival point.
 * @param bulge Signed quarter-angle tangent.
 * @param arc Source circular support.
 * @return True only for a reconstructible support within rounding budgets.
 */
bool CanPackDxf(glm::dvec2 a, glm::dvec2 b, double bulge, const CircularArc& arc) noexcept {
    if (!std::isnormal(arc.radius_) || !std::isnormal(bulge) || std::abs(bulge) > 1. ||
        std::signbit(bulge) != std::signbit(arc.sweep_)) {
        return false;
    }
    const Point from = a - arc.center_, to = b - arc.center_, u = from / arc.radius_,
                v = to / arc.radius_, delta = v - u, sum = u + v;
    for (int i = 0; i < 2; ++i) {
        if (!Normal(from[i]) || !Normal(to[i]) || !Normal(u[i]) || !Normal(v[i]) ||
            !Normal(delta[i]) || !Normal(sum[i]) || (from[i] != 0. && u[i] == 0.) ||
            (to[i] != 0. && v[i] == 0.)) {
            return false;
        }
    }
    const double square = Product(bulge, bulge), minus = 1. - square, plus = 1. + square;
    const double chord = Product(delta.x, delta.x) + Product(delta.y, delta.y);
    if (!std::isnormal(square) || !Normal(minus) || !std::isnormal(chord) ||
        !Normal(Product(2. * bulge, sum.x) - Product(delta.y, minus)) ||
        !Normal(Product(2. * bulge, sum.y) + Product(delta.x, minus)) ||
        !Normal(Product(chord, Product(plus, plus)) - Product(16., square))) {
        return false;
    }

    /*
     * Lower the permitted error and round the measured residuals outward.
     * Both tests must pass even when the chord is short relative to the radius.
     */
    const double w = std::abs(bulge), s = Mul(w, w), p = Add(1., s);
    const double centerScale = Add(Mul(Mul(2., w), Add(Norm(u), Norm(v))), Mul(Norm(delta), p));
    const double distance    = Add(Mul(delta.x, delta.x), Mul(delta.y, delta.y));
    const double radiusScale = Add(Mul(distance, Mul(p, p)), Mul(16., s));
    const double centerBound = std::min(Mul(Gamma(21.), centerScale), Mul(Mul(4., w), Gamma(21.)));
    const double radiusBound = std::min(Mul(Gamma(19.), radiusScale), Mul(Mul(16., s), Gamma(19.)));
    const auto   exact       = Range<true>::Exact;
    const auto   position    = [&](Point point, int i) {
        return (exact(point[i]) - exact(arc.center_[i])) / exact(arc.radius_);
    };
    const auto x = position(a, 0), y = position(a, 1), z = position(b, 0), t = position(b, 1),
               dx = z - x, dy = t - y;
    const auto weight = exact(bulge), sq = weight * weight, k = exact(2.) * weight,
               m = exact(1.) - sq, n = exact(1.) + sq;
    return (k * (x + z) - dy * m).Fits(centerBound) && (k * (y + t) + dx * m).Fits(centerBound) &&
           ((dx * dx + dy * dy) * (n * n) - exact(16.) * sq).Fits(radiusBound) &&
           DxfGeometry::BulgeArc(a, b, bulge).has_value();
}
}

/**
 * @brief Encloses every line and the complete support of every bulged edge.
 * @param vertices Borrowed vertices with outgoing signed bulges.
 * @param closed Adds a final edge to the first vertex.
 * @param maxVertices Upper limit on input vertices.
 * @param maxWork Upper limit in units of one per vertex and 512 per edge.
 * @return Outward rounded bounds or a path-level refusal.
 */
DxfResult<DxfBounds> DxfPath::BulgedBounds(
    std::span<const DxfVertex> vertices,
    bool                       closed,
    std::size_t                maxVertices,
    std::size_t                maxWork) {
    const auto fail = [](const char* reason) {
        return DxfRefusal{{}, std::string("bulged polyline bounds: ") + reason};
    };
    const auto count = vertices.size();
    if (count < 2 || count > std::min<std::size_t>(maxVertices, 200000)) {
        return fail("vertex count exceeds admission or needs at least two vertices");
    }
    const auto edges = closed ? count : count - 1;
    if (edges * 512 + count > std::min<std::size_t>(maxWork, 64u << 20)) {
        return fail("work budget exceeded before vertex scan");
    }
    for (const auto& [p, w] : vertices) {
        if (!std::isfinite(p.x) || !std::isfinite(p.y) || !(std::abs(w) <= 1.)) {
            return fail("nonfinite vertex/bulge or more than a half turn");
        }
    }
    if (!closed && vertices.back().bulge_ != 0.) {
        return fail("open terminal bulge must be zero");
    }
    if (closed && vertices.front().point_ == vertices.back().point_) {
        return fail("closed polyline must not duplicate its first vertex at the seam");
    }

    DxfBounds box{vertices.front().point_, vertices.front().point_};
    for (std::size_t i = 0; i < edges; ++i) {
        const auto& [a, bulge] = vertices[i];
        const auto b           = vertices[i + 1 == count ? 0 : i + 1].point_;
        box                    = DxfGeometry::UnionBounds(box, {b, b});
        if (bulge != 0.) {
            if (a == b) {
                return fail("zero chord cannot carry a nonzero bulge");
            }
            if (std::isnormal(bulge) && Normal(a.x) && Normal(a.y) && Normal(b.x) && Normal(b.y) &&
                !std::isnormal(bulge * bulge)) {
                return fail("support arithmetic overflow or underflow");
            }
            const auto support = Support(a, b, bulge);
            if (!support) {
                return fail("nonfinite or subnormal support interval is not representable");
            }
            box = DxfGeometry::UnionBounds(box, *support);
        }
    }
    return box;
}

}
