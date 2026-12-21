/**
 * @file uv-bounds.cc
 * @brief Expands interval basis derivatives about a cell midpoint.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#include "uv-bounds.h"

#include "solid/nurbs/homogeneous.h"

#include <numeric>

namespace XOS::TS::Solid::Detail {

namespace {

using I     = RimInterval;
using Row   = std::array<I, 3>;
using Table = std::array<Row, 17>;

/**
 * @brief Evaluates interval basis derivatives at a single point on one specified knot span.
 * @param curve Parameter curve.
 * @param cell Fixed nonempty span.
 * @param t Point in the cell.
 * @param order Highest derivative requested.
 * @return Homogeneous derivatives through the requested order.
 */
Table CenterJet(const Curve& curve, std::size_t cell, double t, unsigned order) noexcept {
    const auto                        knots    = curve.Space().Knots();
    const auto                        controls = curve.Controls();
    const auto                        degree   = curve.Space().Degree();
    std::array<std::array<I, 17>, 17> basis;
    basis[0][0]       = I::At(1.);
    const auto center = I::At(t);
    for (unsigned level = 1; level <= degree; ++level) {
        const auto top = std::min(level, order);
        for (unsigned j = level; j > 0; --j) {
            const auto index = cell - level + j;
            const auto lo = I::At(knots[index]), hi = I::At(knots[index + level]);
            const auto inv = I::At(1.) / (hi - lo);
            for (unsigned d = top; d > 0; --d) {
                const auto part = I::At(level) * basis[j - 1][d - 1] * inv;
                basis[j][d]     = j == level ? part : basis[j][d] + part;
                basis[j - 1][d] = I::At(0.) - part;
            }
            const auto part = basis[j - 1][0] * inv;
            basis[j][0] = j == level ? (center - lo) * part : basis[j][0] + (center - lo) * part;
            basis[j - 1][0] = (hi - center) * part;
        }
    }

    Table result{};
    for (unsigned j = 0; j <= degree; ++j) {
        const auto h = controls[cell - degree + j];
        for (unsigned d = 0; d <= order; ++d) {
            const auto b = basis[j][d];
            result[d][0] = result[d][0] + b * I::At(h.x);
            result[d][1] = result[d][1] + b * I::At(h.y);
            result[d][2] = result[d][2] + b * I::At(h.w);
        }
    }
    return result;
}

}

/**
 * @brief Encloses derivatives on one closed subinterval using the polynomial Taylor expansion at
 * its midpoint.
 * @param curve Positive-weight UV spline.
 * @param cell Knot span index.
 * @param range Closed parameter interval.
 * @param order Maximum derivative order through four.
 * @return Cartesian interval derivatives or no value for an unresolved denominator.
 */
std::optional<UVBounds>
EncloseUV(const Curve& curve, std::size_t cell, RimInterval range, unsigned order) noexcept {
    const auto& basis  = curve.Space();
    const auto  degree = basis.Degree();
    if (order > 4 || cell < degree || cell >= basis.Count() || !range.Valid() ||
        !(basis.Knots()[cell] <= range.lo_ && range.hi_ <= basis.Knots()[cell + 1] &&
          basis.Knots()[cell] < basis.Knots()[cell + 1])) {
        return {};
    }
    const bool   point  = range.lo_ == range.hi_;
    const double middle = std::midpoint(range.lo_, range.hi_);
    const auto   center = CenterJet(curve, cell, middle, point ? std::min(order, degree) : degree);
    const auto   delta  = range - I::At(middle);
    std::array<Row, 5> h{};
    for (unsigned d = 0; d <= std::min(degree, order); ++d) {
        h[d] = center[d];
        if (!point) {
            auto   power     = I::At(1.);
            double factorial = 1.;
            for (unsigned j = d + 1; j <= degree; ++j) {
                power = power * delta;
                factorial *= j - d;
                const auto scale = power / I::At(factorial);
                for (unsigned k = 0; k < 3; ++k) {
                    h[d][k] = h[d][k] + center[j][k] * scale;
                }
            }
        }
    }
    if (!(h[0][2].lo_ > 0. && h[0][2].Valid())) {
        return {};
    }

    UVBounds result{};
    for (unsigned d = 0; d <= order; ++d) {
        for (unsigned axis = 0; axis < 2; ++axis) {
            auto v = h[d][axis];
            for (unsigned j = 1; j <= d; ++j) {
                v = v - I::At(kBinomial[d][j]) * h[j][2] * result[d - j][axis];
            }
            result[d][axis] = v / h[0][2];
            if (!result[d][axis].Valid()) {
                return {};
            }
        }
    }
    return result;
}

}
