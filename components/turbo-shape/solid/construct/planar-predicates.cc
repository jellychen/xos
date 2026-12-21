/**
 * @file planar-predicates.cc
 * @brief Resolves uncertain planar determinants using error-free sums and products.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#include "planar-predicates.h"

#include <array>
#include <cmath>
#include <limits>
#include <glm/geometric.hpp>

namespace XOS::TS::Solid {

namespace Detail {
namespace {
using Point             = glm::dvec2;
using Pair              = std::array<double, 2>;
constexpr double kError = std::numeric_limits<double>::epsilon();

/**
 * @brief Splits a signed coordinate difference into two nonoverlapping components.
 * @param a Minuend.
 * @param b Subtrahend.
 * @return Rounded difference followed by its residual.
 */
Pair Difference(double a, double b) noexcept {
    const double h = a - b, v = a - h;
    return {h, (a - (h + v)) + (v - b)};
}

/**
 * @brief Accumulates products as nonoverlapping terms in order of increasing magnitude.
 * @details An incircle has twelve degree-four monomials, each yielding at most
 * sixteen products of coordinate components with eight terms per product.
 */
class Expansion {
public:

    /**
     * @brief Returns the leading term of a fully accumulated determinant.
     * @return A value with the sign of the sum.
     */
    double Leading() const noexcept {
        return size_ ? terms_[size_ - 1] : 0.;
    }

    /**
     * @brief Adds a signed product of two components, optionally multiplied by two more.
     * @param a First difference.
     * @param b Second difference.
     * @param sign Sign in the determinant.
     * @param square Optional difference to square.
     */
    void Product(Pair a, Pair b, double sign, const Pair* square = nullptr) noexcept {
        for (double x : a) {
            if (x == 0.) {
                continue;
            }
            for (double y : b) {
                if (y == 0.) {
                    continue;
                }
                const double p = x * y;
                for (double part : {p, std::fma(x, y, -p)}) {
                    if (part == 0.) {
                        continue;
                    }
                    if (!square) {
                        Add(sign * part);
                        continue;
                    }
                    for (double z : *square) {
                        if (z == 0.) {
                            continue;
                        }
                        const double q = part * z;
                        for (double w : *square) {
                            if (w != 0.) {
                                Multiply(sign * q, w);
                                Multiply(sign * std::fma(part, z, -q), w);
                            }
                        }
                    }
                }
            }
        }
    }

private:

    /**
     * @brief Adds both terms of an exact binary product.
     * @param x First factor.
     * @param y Second factor.
     */
    void Multiply(double x, double y) noexcept {
        const double h = x * y;
        Add(std::fma(x, y, -h));
        Add(h);
    }

    /**
     * @brief Propagates one component through the ordered expansion without dropping residuals.
     * @param value Next signed term.
     */
    void Add(double value) noexcept {
        if (value == 0.) {
            return;
        }
        unsigned n = 0;
        for (unsigned i = 0; i < size_; ++i) {
            const double t = terms_[i], h = value + t, v = h - value;
            const double residual = (value - (h - v)) + (t - v);
            if (residual != 0.) {
                terms_[n++] = residual;
            }
            value = h;
        }
        if (value != 0.) {
            terms_[n++] = value;
        }
        size_ = n;
    }

    /**
     * @brief Only the initialized prefix is live.
     */
    std::array<double, 1536> terms_;
    unsigned                 size_ = 0;
};

/**
 * @brief Recovers the sign when coordinate cancellation makes ordinary orientation uncertain.
 * @param a First vertex.
 * @param b Second vertex.
 * @param c Third vertex.
 * @return Leading term of the oriented determinant.
 */
double ResolveOrientation(Point a, Point b, Point c) noexcept {
    Expansion sum;
    sum.Product(Difference(a.x, c.x), Difference(b.y, c.y), 1.);
    sum.Product(Difference(a.y, c.y), Difference(b.x, c.x), -1.);
    return sum.Leading();
}

/**
 * @brief Retains a product and the first-order errors of its two rounded factors.
 * @param a First leading term and residual.
 * @param b Second leading term and residual.
 * @return Rounded product and its correction.
 */
Pair Product(Pair a, Pair b) noexcept {
    const auto h = a[0] * b[0];
    return {h, std::fma(a[0], b[0], -h) + a[0] * b[1] + a[1] * b[0]};
}

/**
 * @brief Adds two compensated values and keeps the main addition's rounding error.
 * @param a First term.
 * @param b Second term.
 * @return Main sum and accumulated correction.
 */
Pair Sum(Pair a, Pair b) noexcept {
    const auto h = Difference(a[0], -b[0]);
    return {h[0], h[1] + a[1] + b[1]};
}

/**
 * @brief Evaluates a second filter on nearly cocircular points before full expansion.
 * @param a First vertex.
 * @param b Second vertex.
 * @param c Third vertex.
 * @param d Query vertex.
 * @return Determinant with first-order errors compensated.
 */
double CompensatedCircle(Point a, Point b, Point c, Point d) noexcept {
    const Pair x[] = {Difference(a.x, d.x), Difference(b.x, d.x), Difference(c.x, d.x)};
    const Pair y[] = {Difference(a.y, d.y), Difference(b.y, d.y), Difference(c.y, d.y)};
    Pair       sum{};
    for (unsigned i = 0; i < 3; ++i) {
        const auto j = (i + 1) % 3, k = (i + 2) % 3;
        const auto span  = Sum(Product(x[i], x[i]), Product(y[i], y[i]));
        const auto neg   = Product(y[j], x[k]);
        const auto cross = Sum(Product(x[j], y[k]), {-neg[0], -neg[1]});
        sum              = Sum(sum, Product(span, cross));
    }
    return sum[0] + sum[1];
}

/**
 * @brief Evaluates all signed terms of a nearly cocircular determinant.
 * @param a First vertex.
 * @param b Second vertex.
 * @param c Third vertex.
 * @param d Query vertex.
 * @return True if the determinant is strictly positive.
 */
bool ResolveCircle(Point a, Point b, Point c, Point d) noexcept {
    const Pair x[] = {Difference(a.x, d.x), Difference(b.x, d.x), Difference(c.x, d.x)};
    const Pair y[] = {Difference(a.y, d.y), Difference(b.y, d.y), Difference(c.y, d.y)};
    Expansion  sum;
    for (unsigned i = 0; i < 3; ++i) {
        const auto j = (i + 1) % 3, k = (i + 2) % 3;
        for (const auto* z : {&x[i], &y[i]}) {
            sum.Product(x[j], y[k], 1., z);
            sum.Product(y[j], x[k], -1., z);
        }
    }
    return sum.Leading() > 0.;
}
}

/**
 * @brief Filters well-separated orientations before computing the expansion.
 * @param a First vertex.
 * @param b Second vertex.
 * @param c Third vertex.
 * @return Signed determinant or its leading nonzero term.
 */
double Orientation(Point a, Point b, Point c) noexcept {
    const double u = (a.x - c.x) * (b.y - c.y), v = (a.y - c.y) * (b.x - c.x);
    if (u == 0. || v == 0. || std::abs(u - v) > 4. * kError * (std::abs(u) + std::abs(v))) {
        return u - v;
    }
    return ResolveOrientation(a, b, c);
}

/**
 * @brief Uses the translated incircle determinant with a conservative roundoff filter.
 * @param a First triangle corner.
 * @param b Second triangle corner.
 * @param c Third triangle corner.
 * @param d Query vertex.
 * @return True for a positive determinant, leaving exact ties unchanged.
 */
bool InCircle(Point a, Point b, Point c, Point d) noexcept {
    const auto x = a - d, y = b - d, z = c - d;
    const auto u = glm::dot(x, x), v = glm::dot(y, y), w = glm::dot(z, z);
    const auto det =
        u * (y.x * z.y - y.y * z.x) + v * (z.x * x.y - z.y * x.x) + w * (x.x * y.y - x.y * y.x);
    const auto bound = u * (std::abs(y.x * z.y) + std::abs(y.y * z.x)) +
                       v * (std::abs(z.x * x.y) + std::abs(z.y * x.x)) +
                       w * (std::abs(x.x * y.y) + std::abs(x.y * y.x));
    if (std::abs(det) > 16. * kError * bound) {
        return det > 0.;
    }
    const auto refined = CompensatedCircle(a, b, c, d);
    if (std::abs(refined) > 1024. * kError * kError * bound) {
        return refined > 0.;
    }
    return ResolveCircle(a, b, c, d);
}
}

}
