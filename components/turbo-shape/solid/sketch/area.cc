/**
 * @file area.cc
 * @brief Integrates signed areas in sketch coordinates.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#include "area.h"

#include "profile.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <glm/common.hpp>

namespace XOS::TS::Solid {
namespace {

using UV = glm::dvec2;

/**
 * @brief Computes a relative forward error budget.
 * @param n Rounded operations.
 * @return Accumulated rounding factor.
 */
constexpr double Gamma(std::size_t n) noexcept {
    const double u = .5 * std::numeric_limits<double>::epsilon() * static_cast<double>(n);
    return u / (1. - u);
}

/**
 * @brief Integrates a directed chord by Green's theorem.
 * @param a Start.
 * @param b End.
 * @return Contribution and rounding allowance.
 */
AreaEstimate Chord(UV a, UV b) noexcept {
    const double p = a.x * b.y, q = a.y * b.x;
    return {.5 * (p - q), .5 * Gamma(3) * (std::abs(p) + std::abs(q))};
}

/**
 * @brief Computes the fraction of the control triangle occupied by a conic.
 * @param w Positive middle weight.
 * @return Area fraction and truncation allowance.
 */
AreaEstimate Fraction(double w) noexcept {
    const double e = 1. - w;
    if (std::abs(e) <= .5) {
        double beta = 1. / 3., power = 1., total = 0., size = 0., term = 0.;
        for (int k = 0; k < 60; ++k) {
            term = (k + 1.) * power * beta;
            total += term;
            size += std::abs(term);
            power *= 2. * e;
            beta *= (k + 3.) * (k + 1.) / ((2. * k + 4.) * (2. * k + 5.));
        }
        return {2. * w * total, 2. * w * (2. * std::abs(term) + Gamma(512) * size)};
    }
    const double angle  = w < 1. ? std::acos(w) : std::acosh(w);
    const double s      = w < 1. ? std::sin(angle) : std::sinh(angle);
    const double factor = w / (s * s * s);
    return {factor * std::abs(angle - w * s), Gamma(64) * factor * (angle + w * s)};
}

/**
 * @brief Integrates a rational quadratic using its control triangle.
 * @param c Conic with a finite admissible weight.
 * @return Chord plus curved segment contribution.
 */
AreaEstimate ConicArea(const ConicSegment& c) noexcept {
    const auto   u = c.apex_ - c.start_, v = c.end_ - c.start_;
    const double p = u.x * v.y, q = u.y * v.x, triangle = .5 * (p - q);
    const auto   f = Fraction(c.weight_);
    const double a = c.start_.x * c.end_.y, b = c.start_.y * c.end_.x;
    const double size = .5 * (std::abs(a) + std::abs(b)) + std::abs(triangle) * f.value_;
    return {
        .5 * (a - b) + triangle * f.value_,
        Gamma(8) * size + std::abs(triangle) * f.bound_ +
            Gamma(6) * std::max(std::abs(p), std::abs(q)) * f.value_};
}

/**
 * @brief Selects the more accurate of arc integration about the center and about the chord.
 * @param arc Directed circular segment.
 * @param a Start point.
 * @param b End point.
 * @return Selected value and rounding allowance.
 */
AreaEstimate ArcArea(const CircularArc& arc, UV a, UV b) noexcept {
    const auto   c = arc.center_;
    const double r = arc.radius_, start = arc.start_, s = arc.sweep_, end = start + s;
    const double size = std::abs(c.x) + std::abs(c.y), turn = Gamma(1) * r * std::abs(end);
    const double value = r * r * s + r * c.x * (std::sin(end) - std::sin(start)) -
                         r * c.y * (std::cos(end) - std::cos(start));
    const AreaEstimate center{
        .5 * value, .5 * (Gamma(16) * (r * r * std::abs(s) + 2. * r * size) + turn * size)};
    const bool direct = std::abs(s) >= .5;
    double     delta;
    if (direct) {
        delta = s - std::sin(s);
    } else {
        double factor = 1.;
        for (double d : {210., 156., 110., 72., 42., 20.}) {
            factor = 1. - s * s / d * factor;
        }
        delta = s * (s * s) / 6. * factor;
    }
    const auto   u = Gamma(4) * (glm::abs(c) + r), v = u + turn;
    const double ends = u.x * std::abs(b.y) + u.y * std::abs(b.x) + v.x * std::abs(a.y) +
                        v.y * std::abs(a.x) + u.x * v.y + u.y * v.x;
    auto chord = Chord(a, b);
    chord.value_ += .5 * r * r * delta;
    chord.bound_ += .5 * ends +
                    .5 * Gamma(24) * r * r * (std::abs(delta) + (direct ? std::abs(s) + 1. : 0.)) +
                    Gamma(2) * std::abs(chord.value_);
    return chord.bound_ < center.bound_ ? chord : center;
}

/**
 * @brief Tabulates exact binomial coefficients through product degree seventeen.
 * @return Pascal triangle rows.
 */
constexpr auto Binomials() noexcept {
    std::array<std::array<double, 18>, 18> table{};
    for (std::size_t i = 0; i < table.size(); ++i) {
        table[i][0] = table[i][i] = 1.;
        for (std::size_t j = 1; j < i; ++j) {
            table[i][j] = table[i - 1][j] + table[i - 1][j - 1];
        }
    }
    return table;
}

/**
 * @brief Integrates both Bernstein products in one pass through the control polygon.
 * @param points Two to ten polynomial controls.
 * @return Signed contribution and error estimate.
 */
AreaEstimate PolynomialArea(std::span<const UV> points) noexcept {
    static constexpr auto kChoose = Binomials();
    const auto            degree  = points.size() - 1;
    std::array<UV, 18>    terms{};
    UV                    peak{};
    for (std::size_t j = 0; j < degree; ++j) {
        const auto delta = static_cast<double>(degree) * (points[j + 1] - points[j]);
        for (std::size_t i = 0; i <= degree; ++i) {
            const double f =
                kChoose[degree][i] * kChoose[degree - 1][j] / kChoose[2 * degree - 1][i + j];
            const auto v = points[i] * UV(delta.y, delta.x) * f;
            terms[i + j] += v;
            peak = glm::max(peak, glm::abs(v));
        }
    }
    UV sum{}, size{};
    for (std::size_t i = 0; i < 2 * degree; ++i) {
        sum += terms[i];
        size += glm::abs(terms[i]);
    }
    const auto   count   = 2 * degree + 1;
    const double product = Gamma(4 * count + 8) * (peak.x + peak.y) * static_cast<double>(count);
    const double scale   = .25 / static_cast<double>(degree);
    return {
        (sum.x - sum.y) * scale,
        (Gamma(4 * points.size() + 16) * (size.x + size.y) + product) * scale};
}

}

/**
 * @brief Integrates all oriented segments and implicit closing chords.
 * @param loop Ordered boundary, positive for counterclockwise orientation.
 * @return Area with an absolute numerical error estimate, absent for invalid curves.
 */
std::optional<AreaEstimate> LoopSignedArea(std::span<const SketchSegment> loop) noexcept {
    AreaEstimate sum{};
    double       size  = 0.;
    std::size_t  count = 0;
    const auto   add   = [&](AreaEstimate item) {
        sum.value_ += item.value_;
        sum.bound_ += item.bound_;
        size += std::abs(item.value_);
        ++count;
    };
    UV first{}, previous{};
    for (const auto& s : loop) {
        const auto start = SegmentPoint(s, 0.), end = SegmentPoint(s, 1.);
        if (!start || !end) {
            return {};
        }
        if (!count) {
            first = *start;
        } else if (previous != *start) {
            add(Chord(previous, *start));
        }
        if (const auto* arc = std::get_if<CircularArc>(&s)) {
            if (!(arc->radius_ > 0.)) {
                return {};
            }
            add(ArcArea(*arc, *start, *end));
        } else if (const auto* conic = std::get_if<ConicSegment>(&s)) {
            if (!(conic->weight_ > 1.e-9 && conic->weight_ < 1.e9)) {
                return {};
            }
            add(ConicArea(*conic));
        } else if (const auto* cubic = std::get_if<PlanarCubic>(&s)) {
            add(PolynomialArea(*cubic));
        } else if (const auto* bezier = std::get_if<std::span<const UV>>(&s)) {
            add(PolynomialArea(*bezier));
        } else {
            add(Chord(*start, *end));
        }
        previous = *end;
    }
    if (previous != first) {
        add(Chord(previous, first));
    }
    sum.bound_ += Gamma(count + 1) * size;
    if (!std::isfinite(sum.value_) || !std::isfinite(sum.bound_)) {
        return {};
    }
    return sum;
}

}
