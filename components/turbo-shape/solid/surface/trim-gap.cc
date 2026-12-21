/**
 * @file trim-gap.cc
 * @brief Bounds the distance between a spatial spline and a lifted cubic chain.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#include "trim-gap.h"
#include "solid/curve/span-gap.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <glm/geometric.hpp>

namespace XOS::TS::Solid {
namespace {
using Point             = glm::dvec3;
constexpr auto kInvalid = std::numeric_limits<double>::infinity();

/**
 * @brief Bounds one partial of a rational curve or tensor by the derivative control net.
 * @details In the derivative numerator A' - W' S, a neighboring pair contributes
 * w1(P1-P0) + (w1-w0)(P0-S). The box diagonal bounds the second difference
 * to any evaluated point. A zero knot denominator indicates a possible discontinuity.
 * @param basis Knots on the differentiated axis.
 * @param poles Complete homogeneous control net.
 * @param stride Storage step in this direction.
 * @param periodic Require coincident boundary controls along this direction.
 * @param factors First and second derivative bounds before knot scaling.
 * @param pad Accumulated evaluation roundoff allowance.
 * @return Uniform bound in distance per parameter unit, or infinity.
 */
double Speed(
    const Basis&                basis,
    std::span<const glm::dvec4> poles,
    std::size_t                 stride,
    bool                        periodic,
    glm::dvec2&                 factors,
    double&                     pad) noexcept {
    if (!basis.IsClamped()) {
        return kInvalid;
    }
    Point  lo(kInvalid), hi(-kInvalid);
    double light = kInvalid, heavy = 0.;
    for (const auto p : poles) {
        if (!(p.w > 1e-80 && p.w < 1e80)) {
            return kInvalid;
        }
        const auto cart = Point(p) / p.w;
        lo              = glm::min(lo, cart);
        hi              = glm::max(hi, cart);
        light           = std::min(light, p.w);
        heavy           = std::max(heavy, p.w);
    }
    const double diameter = glm::length(hi - lo);
    const double scale    = std::max({1., glm::length(lo), glm::length(hi)});
    const double noise    = Detail::Gamma(8192) * scale * (heavy / light);
    const auto   ratio    = heavy / light;
    factors = {2. * ratio * (diameter + noise), 4. * ratio * (1. + ratio) * (diameter + noise)};
    pad += noise;
    const auto knots  = basis.Knots();
    const auto degree = basis.Degree();
    double     speed  = 0.;
    for (std::size_t i = 0; i < poles.size(); ++i) {
        const auto j = (i / stride) % basis.Count();
        if (!j) {
            if (periodic && poles[i] != poles[i + stride * (basis.Count() - 1)]) {
                return kInvalid;
            }
            continue;
        }
        const auto span = knots[j + degree] - knots[j];
        if (!(span > 0.)) {
            return kInvalid;
        }
        const auto a = poles[i - stride], b = poles[i];
        const auto delta = glm::length(Point(b) / b.w - Point(a) / a.w);
        const auto bound =
            std::min(a.w, b.w) * (delta + noise) + std::abs(b.w - a.w) * (diameter + noise);
        speed = std::max(speed, degree * bound / light / span);
    }
    return speed * (1. + Detail::Gamma(64));
}

/**
 * @brief Finds the basis derivative scale on a single polynomial interval.
 * @details The convex hull of a cubic must fit inside one knot span. At a
 * break the caller falls back to a first derivative bound valid on both sides.
 * @param basis Clamped and continuous space.
 * @param lo Lowest parameter.
 * @param hi Highest parameter.
 * @return Degree divided by the span width, or infinity when crossing a knot.
 */
double SpanScale(const Basis& basis, double lo, double hi) noexcept {
    const auto knots = basis.Knots();
    const auto it    = std::upper_bound(knots.begin(), knots.end(), lo);
    if (it == knots.begin() || it == knots.end() || *it < hi) {
        return kInvalid;
    }
    return basis.Degree() / (*it - it[-1]);
}
}

/**
 * @brief Combines a chord remainder with the Lipschitz constant of the difference on each UV cubic.
 * @details On a single span of width h, the basis derivative sums in absolute
 * value are at most 2d/h and 4(d/h)² by the derivative recurrence. For P=A/W
 * use W P'' = A'' - P W'' - 2 P' W'. Subtract P from each control in
 * the first two terms and bound the difference by the control box diameter.
 * The resulting bound also applies to mixed partials with the two knot scales.
 * A vector curve with acceleration bounded by M stays within M/(8 n²) of
 * the chord between samples spaced 1/n apart. Across knots use midpoints
 * and bound the full travel instead.
 * @param surface Positive tensor surface.
 * @param edge Bounded spatial spline.
 * @param trim Uniform cubic chain on the edge interval.
 * @param tolerance Maximum allowed error.
 * @return Upper distance when every subinterval passes, otherwise no value.
 */
std::optional<double> BoundTrimGap(
    const Surface&   surface,
    const Curve&     edge,
    const TrimCurve& trim,
    double           tolerance) noexcept {
    const auto* net   = std::get_if<Tensor>(surface.Form());
    const auto  row   = trim.Controls();
    const auto  range = trim.Range();
    if (!net || !(tolerance > 0. && std::isfinite(tolerance)) || edge.Space().Range() != range ||
        row.size() < 4 || (row.size() - 1) % 3) {
        return {};
    }
    double     pad = 0.;
    glm::dvec2 spatial{}, surfaceFactors{};
    const auto speed = Speed(edge.Space(), edge.Controls(), 1, false, spatial, pad);
    glm::dvec2 partial;
    for (int d = 0; d < 2; ++d) {
        const auto limits = net->basis_[d].Range();
        const bool closed = surface.Domain().period_[d] > 0.;
        partial[d]        = Speed(
            net->basis_[d],
            net->controls_,
            d ? net->basis_[0].Count() : 1,
            closed,
            surfaceFactors,
            pad);
        double scale = 1.;
        for (const auto p : row) {
            if (!std::isfinite(p[d]) || (!closed && (p[d] < limits.x || p[d] > limits.y))) {
                return {};
            }
            scale = std::max(scale, std::abs(p[d]));
        }
        pad += Detail::Gamma(256) * scale * partial[d];
    }
    const auto count    = (row.size() - 1) / 3;
    const auto width    = range.y - range.x;
    const auto roundoff = Detail::Gamma(64) * std::max({1., std::abs(range.x), std::abs(range.y)});
    pad += roundoff * speed;
    if (!(pad < tolerance && std::isfinite(speed))) {
        return {};
    }
    double      gap    = 0.;
    std::size_t budget = 1u << 18;
    for (std::size_t i = 0; i < count; ++i) {
        glm::dvec2 delta(0.), bend(0.), lo = row[3 * i], hi = lo;
        for (std::size_t j = 3 * i; j < 3 * i + 3; ++j) {
            const auto step = row[j + 1] - row[j];
            delta           = glm::max(delta, glm::abs(step));
            lo              = glm::min(lo, row[j + 1]);
            hi              = glm::max(hi, row[j + 1]);
            if (j > 3 * i) {
                bend = glm::max(bend, glm::abs(step - (row[j] - row[j - 1])));
            }
        }
        const auto travel =
            (speed * width / count + 3. * glm::dot(delta, partial)) * (1. + Detail::Gamma(64));
        const auto step      = std::max(.125 * tolerance, tolerance - trim.SampledGap() - pad);
        const auto a         = std::lerp(range.x, range.y, double(i) / count);
        const auto b         = std::lerp(range.x, range.y, double(i + 1) / count);
        const auto edgeScale = SpanScale(edge.Space(), a - roundoff, b + roundoff) * width / count;
        const glm::dvec2 scale{
            SpanScale(net->basis_[0], lo.x, hi.x), SpanScale(net->basis_[1], lo.y, hi.y)};
        const auto rate = 3. * glm::dot(scale, delta);
        const auto acceleration =
            (spatial.y * edgeScale * edgeScale + surfaceFactors.y * rate * rate +
             6. * surfaceFactors.x * glm::dot(scale, bend)) *
            (1. + Detail::Gamma(512));
        const auto linear = std::ceil(travel / (1.5 * step));
        const auto curved = std::ceil(std::sqrt(acceleration / (6. * step)));
        const bool chord  = std::isfinite(curved) && curved + 1. < linear;
        const auto needed = chord ? curved : linear;
        if (!(needed >= 0. && needed <= double(budget))) {
            return {};
        }
        const auto n       = std::max(1u, unsigned(needed));
        const auto samples = n + unsigned(chord);
        if (samples > budget) {
            return {};
        }
        budget -= samples;
        // A narrow parameter interval may lose bits when the spatial origin is large.
        const auto extra = (chord ? acceleration / (8. * n * n) : .5 * travel / n) + pad +
                           roundoff * (travel / width) * count;
        for (unsigned j = 0; j < samples; ++j) {
            const auto f  = (i + (j + (chord ? 0. : .5)) / n) / count;
            const auto t  = std::lerp(range.x, range.y, f);
            const auto p  = edge.Point(t);
            const auto uv = trim.Point(t);
            if (!p || !uv) {
                return {};
            }
            const auto q = surface.Point(uv->x, uv->y);
            if (!q) {
                return {};
            }
            const auto bound = glm::distance(*p, *q) + extra;
            if (!(bound <= tolerance)) {
                return {};
            }
            gap = std::max(gap, bound);
        }
    }
    return gap;
}

}
