/**
 * @file proof-bound.cc
 * @brief Bounds the displacement of a bicubic sheet from its signed normal offset.
 * @details Adapted from SolidCore offset/construction/{bernstein,sheets} and
 * surface/offset_definition. See solid/NOTICE.
 */

#include "proof-definition.h"

#include "solid/runtime/work-scope.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

namespace XOS::TS::Solid::Detail {
namespace {
/**
 * @brief Sentinel for an unproved distance and SolidCore's Bernstein degree limit.
 */
constexpr double   kUnknown     = std::numeric_limits<double>::infinity();
constexpr unsigned kDegreeLimit = 128;

/**
 * @brief Shares the reference order of Pascal additions across coefficient products.
 */
constexpr auto kBinomial = [] {
    std::array<std::array<double, kDegreeLimit + 1>, kDegreeLimit + 1> table{};
    for (unsigned n = 0; n <= kDegreeLimit; ++n) {
        table[n][0] = table[n][n] = 1.;
        for (unsigned i = 1; i < n; ++i) {
            table[n][i] = table[n - 1][i - 1] + table[n - 1][i];
        }
    }
    return table;
}();

/**
 * @brief Scalar tensor in Bernstein form with V contiguous, as in the reference convolution.
 */
class Polynomial {
public:

    /**
     * @brief Degrees in U and V, followed by the coefficients of each U row.
     */
    unsigned            u_, v_;
    std::vector<double> c_;

    /**
     * @brief Allocates all coefficients at one initial value.
     * @param u First degree.
     * @param v Second degree.
     * @param value Constant initial coefficient.
     */
    Polynomial(unsigned u, unsigned v, double value = 0.)
        : u_(u), v_(v), c_((u + 1) * (v + 1), value) {
    }

    /**
     * @brief Computes a directional derivative on the local unit square.
     * @param axis Zero for U and one for V.
     * @return Degree-reduced Bernstein polynomial.
     */
    Polynomial Derivative(unsigned axis) const {
        const unsigned stride = axis ? 1 : v_ + 1, degree = axis ? v_ : u_;
        Polynomial     result(u_ - !axis, v_ - axis);
        for (unsigned i = 0; i <= result.u_; ++i) {
            for (unsigned j = 0; j <= result.v_; ++j) {
                const auto k                       = i * (v_ + 1) + j;
                result.c_[i * (result.v_ + 1) + j] = degree * (c_[k + stride] - c_[k]);
            }
        }
        return result;
    }

    /**
     * @brief Applies the tensor product rule with binomial coefficient weights.
     * @param other Second polynomial.
     * @return Product in the sum of the two degrees.
     */
    Polynomial Multiply(const Polynomial& other) const {
        Polynomial result(u_ + other.u_, v_ + other.v_);
        auto       scaled = other.c_;
        const auto width  = other.v_ + 1;
        for (unsigned i = 0; i <= other.u_; ++i) {
            for (unsigned j = 0; j <= other.v_; ++j) {
                auto& y = scaled[i * width + j];
                y       = y * kBinomial[other.u_][i] * kBinomial[other.v_][j];
            }
        }
        for (unsigned i = 0; i <= u_; ++i) {
            for (unsigned j = 0; j <= v_; ++j) {
                const double x = c_[i * (v_ + 1) + j] * kBinomial[u_][i] * kBinomial[v_][j];
                for (unsigned a = 0; a <= other.u_; ++a) {
                    auto*       dest   = result.c_.data() + (i + a) * (result.v_ + 1) + j;
                    const auto* source = scaled.data() + a * width;
                    for (unsigned b = 0; b < width; ++b) {
                        dest[b] += x * source[b];
                    }
                }
            }
        }
        for (unsigned i = 0; i <= result.u_; ++i) {
            for (unsigned j = 0; j <= result.v_; ++j) {
                result.c_[i * (result.v_ + 1) + j] /=
                    kBinomial[result.u_][i] * kBinomial[result.v_][j];
            }
        }
        return result;
    }

    /**
     * @brief Adds another polynomial after raising both to their common degrees.
     * @param other Polynomial to add.
     * @param scale Multiplier of its elevated coefficients.
     * @return Scaled sum.
     */
    Polynomial Add(const Polynomial& other, double scale = 1.) const {
        const auto u = std::max(u_, other.u_), v = std::max(v_, other.v_);
        auto       out = (u == u_ && v == v_) ? *this : Multiply({u - u_, v - v_, 1.});
        if (u != other.u_ || v != other.v_) {
            return out.Add(other.Multiply({u - other.u_, v - other.v_, 1.}), scale);
        }
        for (std::size_t i = 0; i < out.c_.size(); ++i) {
            out.c_[i] += scale * other.c_[i];
        }
        return out;
    }

    /**
     * @brief Restricts a scalar polynomial to one half by midpoint subdivision.
     * @param axis Direction of the split.
     * @param upper Retain the second half.
     * @return Coefficients of the restricted polynomial.
     */
    Polynomial Half(unsigned axis, bool upper) const {
        auto       out    = *this;
        const auto length = axis ? v_ : u_, lines = axis ? u_ : v_, stride = axis ? 1 : v_ + 1;
        for (unsigned i = 0; i <= lines; ++i) {
            auto* c = out.c_.data() + (axis ? i * (v_ + 1) : i);
            for (unsigned r = 0; r < length; ++r) {
                for (unsigned j = 0; j < length - r; ++j) {
                    const auto k                = (upper ? j : length - j - 1) * stride;
                    c[k + (upper ? 0 : stride)] = .5 * c[k] + .5 * c[k + stride];
                }
            }
        }
        return out;
    }
};

/**
 * @brief Cartesian coordinate polynomials of a position or a tangent field.
 */
using Vector = std::array<Polynomial, 3>;

/**
 * @brief Computes a polynomial dot product in XYZ order.
 * @param a First vector field.
 * @param b Second vector field.
 * @return Scalar product.
 */
Polynomial Dot(const Vector& a, const Vector& b) {
    return a[0].Multiply(b[0]).Add(a[1].Multiply(b[1])).Add(a[2].Multiply(b[2]));
}

/**
 * @brief Forms the unnormalized normal.
 * @param a First derivative numerator.
 * @param b Second derivative numerator.
 * @return Cross product.
 */
Vector Cross(const Vector& a, const Vector& b) {
    const auto minor = [&](unsigned i, unsigned j) {
        return a[i].Multiply(b[j]).Add(a[j].Multiply(b[i]), -1.);
    };
    return {minor(1, 2), minor(2, 0), minor(0, 1)};
}

/**
 * @brief Computes the numerator of one homogeneous derivative.
 * @param p Weighted base position.
 * @param w Denominator, constant one for polynomial patches.
 * @param axis U or V derivative.
 * @return Tangent multiplied by the squared denominator.
 */
Vector Tangent(const Vector& p, const Polynomial& w, unsigned axis) {
    Vector result{p[0].Derivative(axis), p[1].Derivative(axis), p[2].Derivative(axis)};
    if (w.u_) {
        const auto dw = w.Derivative(axis);
        for (unsigned i = 0; i < 3; ++i) {
            result[i] = result[i].Multiply(w).Add(p[i].Multiply(dw), -1.);
        }
    }
    return result;
}

/**
 * @brief Converts U-contiguous control points to the scalar fields used by the certificate.
 * @param net One homogeneous Bezier patch.
 * @param weight Uniform weight to remove, or one for a rational base.
 * @return Three coordinate polynomials.
 */
Vector Coordinates(const Tensor& net, double weight) {
    const auto u = net.basis_[0].Degree(), v = net.basis_[1].Degree();
    Vector     p{Polynomial(u, v), Polynomial(u, v), Polynomial(u, v)};
    for (unsigned i = 0; i <= u; ++i) {
        for (unsigned j = 0; j <= v; ++j) {
            const auto q = net.controls_[j * (u + 1) + i];
            for (unsigned c = 0; c < 3; ++c) {
                p[c].c_[i * (v + 1) + j] = q[c] * (1. / weight);
            }
        }
    }
    return p;
}

/**
 * @brief Bounds the radial and tangent errors independently with Bernstein convex hulls.
 */
struct Forms {
    /**
     * @brief Radial residual, squared tangent numerator, squared normal, orientation and weight.
     */
    Polynomial radial_, tangent_, normal2_, side_, weight_;

    /**
     * @brief Propagates the same error forms into a half without fitting again.
     * @param axis U or V subdivision.
     * @param upper Whether to retain the second half.
     * @return Half of each of the five scalar polynomials.
     */
    Forms Half(unsigned axis, bool upper) const {
        return {
            radial_.Half(axis, upper),
            tangent_.Half(axis, upper),
            normal2_.Half(axis, upper),
            side_.Half(axis, upper),
            weight_.Half(axis, upper)};
    }

    /**
     * @brief Tests orientation and normal regularity before bounding the displacement error.
     * @param d Nonzero signed distance.
     * @return Spatial error or infinity when positivity cannot be established.
     */
    double Bound(double d) const {
        for (const auto* form : {&radial_, &tangent_, &normal2_, &side_, &weight_}) {
            if (!std::ranges::all_of(form->c_, [](double v) { return std::isfinite(v); })) {
                return kUnknown;
            }
        }
        const double w = std::ranges::min(weight_.c_);
        const double x = std::ranges::min(normal2_.c_);
        if (!(w > 0. && x > 0. && std::ranges::min(side_.c_) > 0.)) {
            return kUnknown;
        }
        double e = 0.;
        for (const auto v : radial_.c_) {
            e = std::max(e, std::abs(v));
        }
        const double denominator = x * w * w;
        if (!(w * w > 0. && denominator > 0. && std::isfinite(w * w) &&
              std::isfinite(denominator))) {
            return kUnknown;
        }
        const auto t2    = std::max(0., std::ranges::max(tangent_.c_)) / denominator;
        const auto bound = std::sqrt(t2) + (e / (w * w) + t2) / std::abs(d);
        return std::isfinite(bound) ? bound : kUnknown;
    }
};

/**
 * @brief Constructs the Elber-Cohen error forms over one complete common rectangle.
 * @param source Positive-weight base patch.
 * @param net Fitted polynomial bicubic patch.
 * @param d Signed distance to the base.
 * @param worst Largest error on the previously processed cells.
 * @return Accumulated upper bound using the tighter of the whole and four quarters.
 */
double Include(const Tensor& source, const Tensor& net, double d, double worst) {
    const auto u = source.basis_[0].Degree(), v = source.basis_[1].Degree();
    const auto first = source.controls_.front().w;
    const bool weighted =
        std::ranges::any_of(source.controls_, [first](auto p) { return p.w != first; });

    /*
     * The rational tangent residual has degree 10*p+4. Refuse unsupported
     * data before the first convolution indexes the Pascal table.
     */
    const auto degree = std::max(u, v);
    if ((weighted && 10 * degree + 4 > kDegreeLimit) || (!weighted && 6 * degree > kDegreeLimit)) {
        return kUnknown;
    }
    Polynomial w(0, 0, 1.);
    if (weighted) {
        w = Polynomial(u, v);
        for (unsigned i = 0; i <= u; ++i) {
            for (unsigned j = 0; j <= v; ++j) {
                w.c_[i * (v + 1) + j] = source.controls_[j * (u + 1) + i].w;
            }
        }
    }
    const auto p     = Coordinates(source, weighted ? 1. : first);
    auto       delta = Coordinates(net, 1.);
    for (unsigned i = 0; i < 3; ++i) {
        if (weighted) {
            delta[i] = delta[i].Multiply(w);
        }
        delta[i] = delta[i].Add(p[i], -1.);
    }
    const auto a = Tangent(p, w, 0), b = Tangent(p, w, 1);
    const auto normal = Cross(a, b);
    const auto ru = Dot(delta, a), rv = Dot(delta, b);
    auto       side = Dot(delta, normal);
    if (d < 0.) {
        for (auto& value : side.c_) {
            value = -value;
        }
    }
    const Forms forms{
        Dot(delta, delta).Add(w.Multiply(w), -d * d),
        Dot(b, b)
            .Multiply(ru.Multiply(ru))
            .Add(Dot(a, b).Multiply(ru.Multiply(rv)), -2.)
            .Add(Dot(a, a).Multiply(rv.Multiply(rv))),
        Dot(normal, normal),
        std::move(side),
        std::move(w)};
    const double whole = forms.Bound(d);
    if (whole <= worst) {
        return worst;
    }
    for (bool right : {false, true}) {
        const auto half = forms.Half(0, right);
        for (bool upper : {false, true}) {
            worst = std::max(worst, half.Half(1, upper).Bound(d));
            if (worst >= whole) {
                return whole;
            }
        }
    }
    return worst;
}

/**
 * @brief Restricts one direction while refusing a fit span crossing a source knot.
 * @param surface Base or fitted sheet.
 * @param axis Native parameter direction.
 * @param a Start of the net span.
 * @param b End of the net span.
 * @return Exact single-span restriction, or no surface.
 */
Surface Piece(const Surface& surface, unsigned axis, double a, double b) {
    const auto* tensor = surface.ControlNet();
    if (!tensor) {
        return {};
    }
    const auto& basis  = tensor->basis_[axis];
    const auto  domain = basis.Range();
    if (a < domain.x || b > domain.y || basis.Knots()[basis.Span(a) + 1] < b) {
        return {};
    }
    if (domain == glm::dvec2(a, b)) {
        return surface;
    }
    return surface.Segment(axis, a, b);
}
}

/**
 * @brief Rechecks each original bicubic cell against its same-parameter base.
 * @param net Stored sheet.
 * @return Maximum certified distance, or infinity on unsupported or singular data.
 */
double ProofDefinition::Error(const Surface& net) const {
    const auto* source = base_.ControlNet();
    const auto* fitted = net.ControlNet();
    if (!source || !fitted || !std::isfinite(distance_) || distance_ == 0. ||
        fitted->basis_[0].Degree() != 3 || fitted->basis_[1].Degree() != 3) {
        return kUnknown;
    }
    const auto& u     = fitted->basis_[0];
    const auto& v     = fitted->basis_[1];
    double      worst = 0.;
    for (std::size_t i = 3; i < u.Count(); ++i) {
        const auto a = u.Knots()[i], b = u.Knots()[i + 1];
        if (a == b) {
            continue;
        }
        const auto s = Piece(base_, 0, a, b), g = Piece(net, 0, a, b);
        if (!s || !g) {
            return kUnknown;
        }
        for (std::size_t j = 3; j < v.Count(); ++j) {
            const auto c = v.Knots()[j], d = v.Knots()[j + 1];
            if (c == d) {
                continue;
            }
            if (WorkScope::Cancelled()) {
                return kUnknown;
            }
            const auto  patch = Piece(s, 1, c, d), sheet = Piece(g, 1, c, d);
            const auto* base = patch.ControlNet();
            const auto* fit  = sheet.ControlNet();
            if (!base || !fit || fit->controls_.size() != 16 ||
                base->controls_.size() !=
                    (base->basis_[0].Degree() + 1) * (base->basis_[1].Degree() + 1)) {
                return kUnknown;
            }
            worst = Include(*base, *fit, distance_, worst);
            if (!std::isfinite(worst)) {
                return kUnknown;
            }
        }
    }
    return worst;
}

}
