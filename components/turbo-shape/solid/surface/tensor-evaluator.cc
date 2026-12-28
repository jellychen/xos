/**
 * @file tensor-evaluator.cc
 * @brief Evaluates SMLib rational basis derivatives with a streamed control-point reduction.
 * @details C++20 adaptation of NVIDIA USD BRep v1.0.1 SMLib. See solid/NOTICE.
 */

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

#include "tensor-evaluator.h"

#include "solid/nurbs/basis-rows.h"
#include "solid/nurbs/homogeneous.h"

#include <algorithm>
#include <cmath>

namespace XOS::TS::Solid::Detail {

namespace {
using Row         = std::array<double, 17>;
using Derivatives = std::array<Row, 3>;

/**
 * @brief Computes derivatives through order four using the triangular SMLib basis table.
 * @param space Axis knots and degree.
 * @param span Active span.
 * @param t Native parameter.
 * @return Basis derivatives in increasing order with zero rows above the degree.
 */
std::array<Row, 5> FourthRows(const Basis& space, std::size_t span, double t) noexcept {
    std::array<Row, 5> rows{};
    FillBasisRows<false>(space, span, t, 4, rows);
    return rows;
}

/**
 * @brief Evaluates denominator derivatives in V then U, retaining the upstream sum order.
 * @param poles Contiguous Cartesian control points with weights.
 * @param width Active U count.
 * @param height Active V count.
 * @param u U basis rows.
 * @param v V basis rows.
 * @return Derivatives of the rational denominator.
 */
template <unsigned Order>
auto Denominator(
    const glm::dvec4* poles,
    unsigned          width,
    unsigned          height,
    const auto&       u,
    const auto&       v) noexcept {
    std::array<std::array<double, Order + 1>, Order + 1> d{};
    for (unsigned i = 0; i < width; ++i) {
        std::array<double, Order + 1> column{};
        for (unsigned j = 0; j < height; ++j) {
            const auto w = poles[i * height + j].w;
            for (unsigned l = 0; l <= Order; ++l) {
                column[l] += w * v[l][j];
            }
        }
        for (unsigned k = 0; k <= Order; ++k) {
            for (unsigned l = 0; l <= Order - k; ++l) {
                d[k][l] += column[l] * u[k][i];
            }
        }
    }
    return d;
}

/**
 * @brief Accumulates unweighted tensor products in native U-major order.
 * @param poles Active support with unit weights.
 * @param width Active U count.
 * @param height Active V count.
 * @param u U basis derivatives.
 * @param v V basis derivatives.
 * @return A Cartesian jet or no value on overflow.
 */
template <bool Second>
std::optional<SurfaceJet> PolynomialJet(
    const glm::dvec4*  poles,
    unsigned           width,
    unsigned           height,
    const Derivatives& u,
    const Derivatives& v) noexcept {
    SurfaceJet jet;
    for (unsigned i = 0; i < width; ++i) {
        for (unsigned j = 0; j < height; ++j) {
            const glm::dvec3 p(poles[i * height + j]);
            jet.point_ += (u[0][i] * v[0][j]) * p;
            jet.du_ += (u[1][i] * v[0][j]) * p;
            jet.dv_ += (u[0][i] * v[1][j]) * p;
            if constexpr (Second) {
                jet.duu_ += (u[2][i] * v[0][j]) * p;
                jet.duv_ += (u[1][i] * v[1][j]) * p;
                jet.dvv_ += (u[0][i] * v[2][j]) * p;
            }
        }
    }
    if (!Finite(jet.point_) || !Finite(jet.du_) || !Finite(jet.dv_) ||
        (Second && (!Finite(jet.duu_) || !Finite(jet.duv_) || !Finite(jet.dvv_)))) {
        return {};
    }
    return jet;
}

/**
 * @brief Forms one rational basis jet at a time and immediately accumulates its Cartesian pole.
 * @param poles Active support ordered by U then V.
 * @param width Active U count.
 * @param height Active V count.
 * @param u U basis rows.
 * @param v V basis rows.
 * @return Surface jet or no value if the weights or the derivatives overflow.
 */
template <bool Second>
std::optional<SurfaceJet> Reduce(
    const glm::dvec4*  poles,
    unsigned           width,
    unsigned           height,
    const Derivatives& u,
    const Derivatives& v) noexcept {
    const auto   d       = Denominator<Second ? 2 : 1>(poles, width, height, u, v);
    const double inverse = 1. / d[0][0];
    if (!(inverse != 0. && std::isfinite(inverse))) {
        return {};
    }
    SurfaceJet result;
    for (unsigned i = 0; i < width; ++i) {
        for (unsigned j = 0; j < height; ++j) {
            const auto&      h = poles[i * height + j];
            const glm::dvec3 p(h);
            const double     a = h.w * u[0][i], b = h.w * u[1][i];
            const double     value = a * v[0][j] * inverse;
            const double     dv    = (a * v[1][j] - d[0][1] * value) * inverse;
            const double     du    = (b * v[0][j] - d[1][0] * value) * inverse;
            result.point_ += value * p;
            result.dv_ += dv * p;
            result.du_ += du * p;
            if constexpr (Second) {
                const double vv = (a * v[2][j] - 2. * d[0][1] * dv - d[0][2] * value) * inverse;
                const double uv =
                    (b * v[1][j] - d[0][1] * du - d[1][0] * dv - d[1][1] * value) * inverse;
                const double uu =
                    (h.w * u[2][i] * v[0][j] - 2. * d[1][0] * du - d[2][0] * value) * inverse;
                result.dvv_ += vv * p;
                result.duv_ += uv * p;
                result.duu_ += uu * p;
            }
        }
    }
    if (!Finite(result.point_) || !Finite(result.du_) || !Finite(result.dv_) ||
        (Second && (!Finite(result.duu_) || !Finite(result.duv_) || !Finite(result.dvv_)))) {
        return {};
    }
    return result;
}
}

/**
 * @brief Validates polynomial form once without inferring it from a local control block.
 * @param tensor Immutable source control net.
 * @param form Original representation of the surface.
 */
TensorEvaluator::TensorEvaluator(const Tensor& tensor, Form form) noexcept
    : tensor_(tensor),
      polynomial_(
          form == Form::Polynomial &&
          std::ranges::all_of(tensor.controls_, [](const auto& p) { return p.w == 1.; })) {
}

/**
 * @brief Accumulates fourth-order derivatives in the original pole order.
 * @param uv Native coordinates.
 * @param result Zero-initialized triangular output table.
 * @return True when all fifteen vectors are finite.
 */
bool TensorEvaluator::Partials(glm::dvec2 uv, SurfacePartials& result) noexcept {
    if (!std::isfinite(uv.x) || !std::isfinite(uv.y)) {
        return false;
    }
    const auto& [a, b] = tensor_.basis_;
    uv.x               = std::clamp(uv.x, a.Range().x, a.Range().y);
    uv.y               = std::clamp(uv.y, b.Range().x, b.Range().y);
    Load(a.Span(uv.x), b.Span(uv.y));
    const auto     u = FourthRows(a, u_span_, uv.x), v = FourthRows(b, v_span_, uv.y);
    const unsigned width = a.Degree() + 1, height = b.Degree() + 1;
    if (polynomial_) {
        for (unsigned k = 0; k <= 4; ++k) {
            for (unsigned l = 0; l <= 4 - k; ++l) {
                auto& value = result[k][l];
                for (unsigned x = 0; x < width; ++x) {
                    for (unsigned y = 0; y < height; ++y) {
                        value += (u[k][x] * v[l][y]) * glm::dvec3(poles_[x * height + y]);
                    }
                }
                if (!Finite(value)) {
                    return false;
                }
            }
        }
        return true;
    }
    const auto   d       = Denominator<4>(poles_.data(), width, height, u, v);
    const double inverse = 1. / d[0][0];
    if (!std::isfinite(inverse) || inverse == 0.) {
        return false;
    }
    for (unsigned x = 0; x < width; ++x) {
        for (unsigned y = 0; y < height; ++y) {
            const auto&                          h = poles_[x * height + y];
            std::array<std::array<double, 5>, 5> basis;
            for (unsigned k = 0; k <= 4; ++k) {
                for (unsigned l = 0; l <= 4 - k; ++l) {
                    double value = h.w * u[k][x] * v[l][y];
                    for (unsigned j = 1; j <= l; ++j) {
                        value -= kBinomial[l][j] * d[0][j] * basis[k][l - j];
                    }
                    for (unsigned i = 1; i <= k; ++i) {
                        value -= kBinomial[k][i] * d[i][0] * basis[k - i][l];
                        double mixed = 0.;
                        for (unsigned j = 1; j <= l; ++j) {
                            mixed += kBinomial[l][j] * d[i][j] * basis[k - i][l - j];
                        }
                        value -= kBinomial[k][i] * mixed;
                    }
                    basis[k][l] = value * inverse;
                    result[k][l] += basis[k][l] * glm::dvec3(h);
                }
            }
        }
    }
    for (unsigned k = 0; k <= 4; ++k) {
        for (unsigned l = 0; l <= 4 - k; ++l) {
            if (!Finite(result[k][l])) {
                return false;
            }
        }
    }
    return true;
}

/**
 * @brief Packs each active pole once per knot-span change.
 * @param us Active U span.
 * @param vs Active V span.
 */
void TensorEvaluator::Load(std::size_t us, std::size_t vs) noexcept {
    const auto& [u, v] = tensor_.basis_;
    const auto start   = (vs - v.Degree()) * u.Count() + us - u.Degree();
    for (unsigned j = 0; j <= v.Degree(); ++j) {
        const auto* row = tensor_.controls_.data() + start + j * u.Count();
        for (unsigned i = 0; i <= u.Degree(); ++i) {
            const auto h                     = row[i];
            poles_[i * (v.Degree() + 1) + j] = {glm::dvec3(h) * (1. / h.w), h.w};
        }
    }
    u_span_ = us;
    v_span_ = vs;
}

/**
 * @brief Reuses the active control block for successive iterations in a knot rectangle.
 * @param u Native first coordinate.
 * @param v Native second coordinate.
 * @param second Include the second derivatives.
 * @return Surface jet or no value on a numerical failure.
 */
std::optional<SurfaceJet> TensorEvaluator::Evaluate(double u, double v, bool second) noexcept {
    const auto& [a, b] = tensor_.basis_;
    if (!std::isfinite(u) || !std::isfinite(v)) {
        return {};
    }
    u = std::clamp(u, a.Range().x, a.Range().y);
    v = std::clamp(v, b.Range().x, b.Range().y);
    return Extrapolate(u, v, second);
}

std::optional<SurfaceJet>
TensorEvaluator::Column(std::size_t span, const Derivatives& rows, double v) noexcept {
    const auto& [a, b] = tensor_.basis_;
    if (!std::isfinite(v) || span < a.Degree() || span >= a.Count()) {
        return {};
    }
    v             = std::clamp(v, b.Range().x, b.Range().y);
    const auto vs = b.Count() == b.Degree() + 1 ? b.Degree() : b.Span(v);
    if (span != u_span_ || vs != v_span_) {
        Load(span, vs);
    }

    /*
     * Quarter cylinders have one linear generator. Keeping both loop bounds
     * constant allows the six poles to remain in registers without regrouping
     * the rational denominator or any of the three Cartesian sums.
     */
    Derivatives column;
    if (polynomial_) {
        FillShortRows<false, false>(b, vs, v, column);
        return PolynomialJet<false>(poles_.data(), a.Degree() + 1, b.Degree() + 1, rows, column);
    }
    if (a.Degree() == 2 && b.Degree() == 1) {
        FillKnotRows<false, false>(b.Knots(), 1, vs, v, column);
        return Reduce<false>(poles_.data(), 3, 2, rows, column);
    }
    // Setback and curvature blends reuse these square stencils at every quadrature node.
    if (a.Degree() == 4 && b.Degree() == 4) {
        FillKnotRows<false, false>(b.Knots(), 4, vs, v, column);
        return Reduce<false>(poles_.data(), 5, 5, rows, column);
    }
    if (a.Degree() == 5 && b.Degree() == 5) {
        FillKnotRows<false, false>(b.Knots(), 5, vs, v, column);
        return Reduce<false>(poles_.data(), 6, 6, rows, column);
    }
    FillShortRows<false, false>(b, vs, v, column);
    return Reduce<false>(poles_.data(), a.Degree() + 1, b.Degree() + 1, rows, column);
}

/**
 * @brief Evaluates only the point and derivatives along an isoparametric curve.
 * @param axis Fixed coordinate, zero for U or one for V.
 * @param uv Native surface coordinates, clamped to the support.
 * @return Position, first and second derivatives or no value on numerical failure.
 */
std::optional<std::array<glm::dvec3, 3>> TensorEvaluator::IsoJet(int axis, glm::dvec2 uv) noexcept {
    if ((axis != 0 && axis != 1) || !std::isfinite(uv.x) || !std::isfinite(uv.y)) {
        return {};
    }
    const auto&  fixed = tensor_.basis_[axis];
    const auto&  basis = tensor_.basis_[1 - axis];
    const auto   range = fixed.Range();
    const bool   start = uv[axis] == range.x;
    const auto   knots = fixed.Knots();
    const double width =
        start ? knots[fixed.Degree() + 1] - range.x : range.y - knots[fixed.Count() - 1];
    /*
     * At a clamped end only one column contributes, provided the end span
     * survives the knot search and its basis value rounds to exactly one.
     */
    if (polynomial_ || (!start && uv[axis] != range.y) || !fixed.IsClamped() || width < 1.e-12 ||
        width * (1. / width) != 1. ||
        fixed.Span(uv[axis]) != (start ? fixed.Degree() : fixed.Count() - 1)) {
        const auto jet = Evaluate(uv.x, uv.y, true);
        if (!jet) {
            return {};
        }
        return std::array{jet->point_, axis ? jet->du_ : jet->dv_, axis ? jet->duu_ : jet->dvv_};
    }

    const auto   interval = basis.Range();
    const double t        = std::clamp(uv[1 - axis], interval.x, interval.y);
    const auto   span     = basis.Span(t);
    Derivatives  rows;
    FillShortRows<false, true>(basis, span, t, rows);
    const std::size_t stride = axis ? 1 : tensor_.basis_[0].Count();
    const std::size_t edge   = start ? 0 : (fixed.Count() - 1) * (axis ? basis.Count() : 1);
    const auto*       poles  = tensor_.controls_.data() + edge + stride * (span - basis.Degree());

    glm::dvec3 d(0.);
    for (unsigned i = 0; i <= basis.Degree(); ++i) {
        const double w = poles[i * stride].w;
        d.x += w * rows[0][i];
        d.y += w * rows[1][i];
        d.z += w * rows[2][i];
    }
    const double inverse = 1. / d.x;
    if (inverse == 0. || !std::isfinite(inverse)) {
        return {};
    }
    std::array<glm::dvec3, 3> result{};
    for (unsigned i = 0; i <= basis.Degree(); ++i) {
        const auto&  h      = poles[i * stride];
        const auto   point  = glm::dvec3(h) * (1. / h.w);
        const double value  = h.w * rows[0][i] * inverse;
        const double first  = (h.w * rows[1][i] - d.y * value) * inverse;
        const double second = (h.w * rows[2][i] - 2. * d.y * first - d.z * value) * inverse;
        result[0] += value * point;
        result[1] += first * point;
        result[2] += second * point;
    }
    if (!Finite(result[0]) || !Finite(result[1]) || !Finite(result[2])) {
        return {};
    }
    return result;
}

/**
 * @brief Enables the SMLib out-of-bounds mode without changing the shared surface.
 * @param u First parameter, including roundoff beyond the outer knots.
 * @param v Second parameter.
 * @param second Include the second derivatives.
 * @param lower Per-axis lower limits at interior knots.
 * @return Tensor jet or no value on failure.
 */
std::optional<SurfaceJet>
TensorEvaluator::Extrapolate(double u, double v, bool second, glm::bvec2 lower) noexcept {
    const auto& [a, b] = tensor_.basis_;
    if (!std::isfinite(u) || !std::isfinite(v)) {
        return {};
    }
    if (last_ && last_u_ == u && last_v_ == v && second_ == second && last_lower_ == lower) {
        return last_;
    }
    const auto span = [](const Basis& space, std::size_t previous, double t, bool left) {
        const auto knots = space.Knots();
        /*
         * At the domain start the native search can skip a tiny span
         * even when the preceding query was inside that span.
         */
        if (previous && t > knots[space.Degree()] &&
            (knots[previous] < t || (!left && knots[previous] == t)) && t < knots[previous + 1]) {
            return previous;
        }
        return space.Span(t, left);
    };
    const auto us = span(a, u_span_, u, lower.x), vs = span(b, v_span_, v, lower.y);
    if (us != u_span_ || vs != v_span_) {
        Load(us, vs);
    }
    const auto evaluate = [&]<bool Second>() {
        Derivatives du, dv;
        FillShortRows<false, Second>(a, us, u, du);
        FillShortRows<false, Second>(b, vs, v, dv);
        if (polynomial_) {
            return PolynomialJet<Second>(poles_.data(), a.Degree() + 1, b.Degree() + 1, du, dv);
        }
        return Reduce<Second>(poles_.data(), a.Degree() + 1, b.Degree() + 1, du, dv);
    };
    last_lower_ = lower;
    last_u_     = u;
    last_v_     = v;
    second_     = second;
    last_ = second ? evaluate.template operator()<true>() : evaluate.template operator()<false>();
    return last_;
}

/**
 * @brief Shares basis rows and pole blocks only within the current worker.
 * @param domain Parameter bounds and seam metadata.
 * @param u Requested columns.
 * @param v Requested rows.
 * @param output Destination for the requested rows.
 * @param second Include the second derivatives.
 * @return True after every jet has been written.
 */
bool TensorEvaluator::Grid(
    const ParameterDomain&  domain,
    std::span<const double> u,
    std::span<const double> v,
    std::span<SurfaceJet>   output,
    bool                    second) noexcept {
    if (u.empty() || v.empty() || output.size() / u.size() != v.size() ||
        output.size() % u.size()) {
        return false;
    }
    const auto& [a, b]  = tensor_.basis_;
    const auto evaluate = [&]<bool Second>() {
        constexpr std::size_t          kTile = 32;
        std::array<Derivatives, kTile> columns;
        std::array<std::size_t, kTile> spans;
        for (std::size_t base = 0; base < u.size(); base += kTile) {
            const auto width = std::min(kTile, u.size() - base);
            for (std::size_t j = 0; j < width; ++j) {
                const auto x = domain.Clamp(domain.Wrap({u[base + j], 0.})).x;
                if (!std::isfinite(u[base + j]) || !std::isfinite(x)) {
                    return false;
                }
                spans[j] = a.Span(x);
                FillShortRows<false, Second>(a, spans[j], x, columns[j]);
            }
            for (std::size_t i = 0; i < v.size(); ++i) {
                const auto y = domain.Clamp(domain.Wrap({0., v[i]})).y;
                if (!std::isfinite(v[i]) || !std::isfinite(y)) {
                    return false;
                }
                const auto  vs = b.Span(y);
                Derivatives row;
                FillShortRows<false, Second>(b, vs, y, row);
                for (std::size_t j = 0; j < width; ++j) {
                    if (u_span_ != spans[j] || v_span_ != vs) {
                        Load(spans[j], vs);
                    }
                    const auto sample =
                        polynomial_
                            ? PolynomialJet<Second>(
                                  poles_.data(), a.Degree() + 1, b.Degree() + 1, columns[j], row)
                            : Reduce<Second>(
                                  poles_.data(), a.Degree() + 1, b.Degree() + 1, columns[j], row);
                    if (!sample) {
                        return false;
                    }
                    output[i * u.size() + base + j] = *sample;
                }
            }
        }
        return true;
    };
    return second ? evaluate.template operator()<true>() : evaluate.template operator()<false>();
}

}
