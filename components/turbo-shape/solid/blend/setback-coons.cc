/**
 * @file setback-coons.cc
 * @brief Merges adjacent knot vectors, corrects twists and forms compatible corner surfaces.
 * @details C++20 adaptation of SMLib N_CrvsMakeCompatibleAdjKnots,
 * N_CrvFuncMultiplyCrv, N_ApproxCrossBoundaryDerivs and N_CreateCoonsBoundaryCrvs.
 * See solid/NOTICE.
 */

#include "setback-coons.h"

#include "solid/runtime/work-scope.h"
#include "solid/surface/tensor.h"

#include <algorithm>
#include <bit>
#include <cmath>
#include <numbers>
#include <glm/geometric.hpp>

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

namespace XOS::TS::Solid::Detail {
namespace {
using Point = glm::dvec3;
using Pole  = glm::dvec4;
using Cubic = std::array<Point, 4>;
using Ends  = std::array<Point, 2>;
using Group = std::array<SetbackSide*, 4>;

/**
 * @brief Merges all interior knot multiplicities after raising to a common degree.
 * @param group Two opposing boundaries from each sector sharing the same spoke.
 * @param degree Final degree including the transverse field's linear factor.
 * @return Normalized common space with the maximum multiplicity of each knot.
 */
std::optional<Basis> Compatible(const Group& group, unsigned degree) {
    constexpr double                         kParameterTolerance = 1.e-12;
    std::vector<std::pair<double, unsigned>> entries;
    for (const auto* side : group) {
        for (const auto* curve : {&side->position_, &side->field_}) {
            const auto& basis = curve->Space();
            const auto  knots = basis.Knots();
            for (std::size_t i = basis.Degree() + 1; i < basis.Count();) {
                std::size_t end = i + 1;
                while (knots[end] == knots[i]) {
                    ++end;
                }
                entries.emplace_back(knots[i], unsigned(end - i) + degree - basis.Degree());
                i = end;
            }
        }
    }
    std::sort(entries.begin(), entries.end());
    std::vector<double> knots(degree + 1, 0.);
    knots.reserve(2 * (degree + 1) + entries.size());
    for (std::size_t i = 0; i < entries.size();) {
        unsigned copies = entries[i].second;
        double   sum    = entries[i].first;
        auto     end    = i + 1;
        while (end < entries.size() &&
               entries[end].first - entries[i].first <= kParameterTolerance) {
            sum += entries[end].first;
            copies = std::max(copies, entries[end++].second);
        }
        knots.insert(knots.end(), copies, sum / double(end - i));
        i = end;
    }
    knots.insert(knots.end(), degree + 1, 1.);
    return Basis::Adopt(degree, std::move(knots));
}

/**
 * @brief Evaluates a polynomial spline blossom on a subset of an elevated knot tuple.
 * @param curve Input polynomial.
 * @param nodes Consecutive target knots.
 * @param mask Tuple positions consumed by the old polynomial.
 * @return Blossom value computed by the polar de Boor recursion.
 */
Point Blossom(const Curve& curve, std::span<const double> nodes, unsigned mask) {
    const auto&          space = curve.Space();
    const auto           knots = space.Knots();
    const auto           p     = space.Degree();
    const auto           span  = space.Span(.5 * (nodes.front() + nodes.back()));
    std::array<Point, 7> controls;
    for (unsigned i = 0; i <= p; ++i) {
        controls[i] = Point(curve.Controls()[span - p + i]);
    }
    unsigned row = 0;
    for (unsigned i = 0; i < nodes.size(); ++i) {
        if (!(mask & (1u << i))) {
            continue;
        }
        ++row;
        for (unsigned j = p; j >= row; --j) {
            const auto index = span - p + j;
            const auto alpha =
                (nodes[i] - knots[index]) / (knots[index + p + 1 - row] - knots[index]);
            controls[j] = glm::mix(controls[j - 1], controls[j], alpha);
        }
    }
    return controls[p];
}

/**
 * @brief Elevates and scales a spline while inserting the common knots.
 * @details The product blossom assigns the linear factor to one of the unused arguments.
 * Averaging over those assignments also elevates lower-degree constant fields.
 * @param curve Position or unscaled derivative.
 * @param basis Common target space.
 * @param scale Linear factor at zero and one.
 * @return Exact polynomial product in the target space or failure.
 */
std::optional<Curve> Align(const Curve& curve, const Basis& basis, glm::dvec2 scale) {
    const auto p = curve.Space().Degree(), q = basis.Degree();
    if (q < p || q > 6 || (q == p && scale != glm::dvec2(1.))) {
        return {};
    }
    if (p == q && std::ranges::equal(curve.Space().Knots(), basis.Knots())) {
        return curve;
    }
    const unsigned    limit = 1u << q;
    std::vector<Pole> controls;
    controls.reserve(basis.Count());
    for (std::size_t i = 0; i < basis.Count(); ++i) {
        const auto nodes = basis.Knots().subspan(i + 1, q);
        Point      value{};
        unsigned   terms = 0;
        for (unsigned mask = 1; mask < limit; ++mask) {
            if (unsigned(std::popcount(mask)) != p) {
                continue;
            }
            double factor = 1.;
            if (scale != glm::dvec2(1.)) {
                double sum = 0.;
                for (unsigned j = 0; j < q; ++j) {
                    if (!(mask & (1u << j))) {
                        sum += nodes[j];
                    }
                }
                factor = glm::mix(scale.x, scale.y, sum / (q - p));
            }
            value += factor * Blossom(curve, nodes, mask);
            ++terms;
        }
        controls.emplace_back(value / double(terms), 1.);
    }
    return Curve::Adopt(Basis(basis), std::move(controls));
}

/**
 * @brief Reconciles the opposing rims and both transverse fields along each shared spoke.
 * @param sectors Mutable six-sector ring.
 * @param degree Requested final degree.
 * @param scale Apply the linear derivative factor on the first pass only.
 * @return True once each shared direction has a single knot vector.
 */
bool Reconcile(std::span<SetbackSector, 6> sectors, unsigned degree, bool scale) {
    for (unsigned i = 0; i < 6; ++i) {
        auto&       current  = sectors[i];
        auto&       previous = sectors[(i + 5) % 6];
        const Group group{&current[0], &current[3], &previous[1], &previous[2]};
        auto        basis = Compatible(group, degree);
        if (!basis || WorkScope::Cancelled()) {
            return false;
        }
        for (auto* side : group) {
            auto position = Align(side->position_, *basis, glm::dvec2(1.));
            auto field    = Align(side->field_, *basis, scale ? side->scale_ : glm::dvec2(1.));
            if (!position || !field) {
                return false;
            }
            side->position_ = std::move(*position);
            side->field_    = std::move(*field);
        }
    }
    return true;
}

/**
 * @brief Evaluates an endpoint derivative without expanding a full basis row.
 * @param curve Clamped unit-domain polynomial.
 * @param end Zero for the start or one for the end.
 * @return First derivative.
 */
Point Tangent(const Curve& curve, unsigned end) {
    const auto& b     = curve.Space();
    const auto  knots = b.Knots();
    const auto  poles = curve.Controls();
    const auto  j     = end ? b.Count() - 2 : 0;
    const auto  width = end ? 1. - knots[b.Count() - 1] : knots[b.Degree() + 1];
    return Point(poles[j + 1] - poles[j]) * (double(b.Degree()) / width);
}

/**
 * @brief Inserts the end knots required by the angular cross-derivative tolerance.
 * @param field Transverse curve before the second compatibility pass.
 * @param twists Requested start and end derivatives.
 * @param angle SMLib angular limit in degrees.
 * @return Corrected curve or no value if refinement fails.
 */
std::optional<Curve> Correct(const Curve& field, const Ends& twists, double angle) {
    const auto&          basis   = field.Space();
    const auto           knots   = basis.Knots();
    const auto           poles   = field.Controls();
    const auto           p       = basis.Degree();
    const double         radians = angle * std::numbers::pi / 180.;
    const double         sine    = std::sin(radians);
    const glm::dvec2     width{knots[p + 1], 1. - knots[basis.Count() - 1]};
    std::optional<Curve> edited;
    for (unsigned i = 0; i < 2; ++i) {
        const auto origin   = Point(i ? poles.back() : poles.front());
        const auto neighbor = Point(poles[i ? basis.Count() - 2 : 1]);
        const auto target   = origin + twists[i] * (width[i] * (i ? -1. : 1.) / p);
        if (glm::dot(neighbor, target) >=
            std::cos(radians) * glm::length(neighbor) * glm::length(target)) {
            continue;
        }
        const auto   prior = Tangent(field, i);
        const double h     = sine * p * glm::length(origin) /
                         (glm::length(twists[i] - prior) + sine * glm::length(prior));
        if (!(h > 0. && h <= width[i])) {
            return {};
        }
        edited = (edited ? *edited : field).Insert(i ? 1. - h : h);
        if (!edited) {
            return {};
        }
    }
    const auto& source = edited ? *edited : field;
    const auto  c      = source.Controls();
    // Splitting a single span at either end changes the widths at both ends.
    const auto        refined = source.Space().Knots();
    const auto        first   = refined[p + 1] - refined[p];
    const auto        last    = refined[c.size()] - refined[c.size() - 1];
    std::vector<Pole> result(c.begin(), c.end());
    result[1]                 = result.front() + Pole(twists[0] * (first / p), 0.);
    result[result.size() - 2] = result.back() - Pole(twists[1] * (last / p), 0.);
    return Curve::Adopt(Basis(source.Space()), std::move(result));
}

/**
 * @brief Averages the crossing derivatives independently at the four corners.
 * @param sector Aligned position and cross derivative pairs.
 * @return False on an unresolved angular fit.
 */
bool MatchTwists(SetbackSector& sector) {
    constexpr double    kAngle = std::numbers::pi / 18.;
    std::array<Ends, 4> twists;
    std::array<bool, 4> change{};
    for (unsigned i = 0; i < 2; ++i) {
        for (unsigned j = 0; j < 2; ++j) {
            const auto x = j ? 3 : 0, y = i ? 2 : 1;
            const auto a = Tangent(sector[x].field_, i);
            const auto b = Tangent(sector[y].field_, j);
            if (glm::length(a - b) > 1.e-7) {
                change[x] = change[y] = true;
            }
            twists[x][i] = twists[y][j] = .5 * (a + b);
        }
    }
    for (unsigned i = 0; i < 4; ++i) {
        if (change[i]) {
            auto field = Correct(sector[i].field_, twists[i], i >= 2 ? .5 * kAngle : kAngle);
            if (!field) {
                return false;
            }
            sector[i].field_ = std::move(*field);
        }
    }
    return true;
}

/**
 * @brief Blossoms the cubic Hermite basis in the actual compatible knot space.
 * @param basis Target clamped degree-four or degree-six space.
 * @return Coefficients of the two endpoint values and their tangents.
 */
std::vector<Pole> Weights(const Basis& basis) {
    std::vector<Pole> result;
    result.reserve(basis.Count());
    const auto p = basis.Degree();
    for (std::size_t i = 0; i < basis.Count(); ++i) {
        double x = 0., y = 0., z = 0.;
        for (const auto t : basis.Knots().subspan(i + 1, p)) {
            z += t * y;
            y += t * x;
            x += t;
        }
        x /= p;
        y *= 2. / (p * (p - 1));
        z *= 6. / (p * (p - 1) * (p - 2));
        result.emplace_back(1. - 3. * y + 2. * z, x - 2. * y + z, 3. * y - 2. * z, z - y);
    }
    return result;
}

/**
 * @brief Applies the four precomputed Hermite weights.
 * @param h Blossom weights.
 * @param a Start value.
 * @param da Start derivative.
 * @param b End value.
 * @param db End derivative.
 * @return Combined Cartesian vector.
 */
Point Combine(Pole h, Point a, Point da, Point b, Point db) {
    return h.x * a + h.y * da + h.z * b + h.w * db;
}

/**
 * @brief Combines both Hermite surfaces and removes the shared corner tensor.
 * @param sector Mutually compatible boundary data with aligned mixed derivatives.
 * @param ends Exact shared rim midpoints of the bottom and left boundaries.
 * @return Tensor support interpolating its four sides.
 */
Surface Coons(const SetbackSector& sector, const Ends& ends) {
    const auto& [bottom, left, right, top] = sector;
    std::array<Cubic, 4> corners{};
    for (unsigned i = 0; i < 2; ++i) {
        const auto& column = i ? right : left;
        for (unsigned j = 0; j < 2; ++j) {
            const auto& row           = j ? top : bottom;
            const auto  a             = i ? row.position_.Space().Count() - 1 : 0;
            const auto  b             = j ? column.position_.Space().Count() - 1 : 0;
            corners[2 * j][2 * i]     = Point(row.position_.Controls()[a]);
            corners[2 * j][2 * i + 1] = Point(column.field_.Controls()[b]);
            corners[2 * j + 1][2 * i] = Point(row.field_.Controls()[a]);
            corners[2 * j + 1][2 * i + 1] =
                .5 * (Tangent(row.field_, i) + Tangent(column.field_, j));
        }
    }
    Tensor net{
        {bottom.position_.Space(), left.position_.Space()},
        {}
    };
    const auto s = Weights(net.basis_[0]), t = Weights(net.basis_[1]);
    net.controls_.reserve(s.size() * t.size());
    for (std::size_t j = 0; j < t.size(); ++j) {
        Cubic correction;
        for (unsigned k = 0; k < 4; ++k) {
            correction[k] =
                Combine(t[j], corners[0][k], corners[1][k], corners[2][k], corners[3][k]);
        }
        const auto a  = Point(left.position_.Controls()[j]) - correction[0];
        const auto da = Point(left.field_.Controls()[j]) - correction[1];
        const auto b  = Point(right.position_.Controls()[j]) - correction[2];
        const auto db = Point(right.field_.Controls()[j]) - correction[3];
        for (std::size_t i = 0; i < s.size(); ++i) {
            const auto along  = Combine(s[i], a, da, b, db);
            const auto across = Combine(
                t[j],
                Point(bottom.position_.Controls()[i]),
                Point(bottom.field_.Controls()[i]),
                Point(top.position_.Controls()[i]),
                Point(top.field_.Controls()[i]));
            net.controls_.emplace_back(along + across, 1.);
        }
    }
    // The fitted midpoints may differ from the true circular splits. Give both
    // sides of each spoke the exact same endpoint used by the incident wall.
    net.controls_[s.size() - 1]              = Pole(ends[0], 1.);
    net.controls_[s.size() * (t.size() - 1)] = Pole(ends[1], 1.);
    return Surface::Nurbs(std::move(net));
}
}

/**
 * @brief Merges knots twice, with independent angular corrections between the passes.
 * @param sectors Adjacent sectors sharing their radial boundaries.
 * @param rim Exact original curves for the shared split vertices.
 * @return Six ordered patches or no value for a failed fit.
 */
std::optional<std::array<Surface, 6>> CloseSetback(
    std::span<SetbackSector, 6> sectors,
    std::span<const Curve, 6>   rim) {
    unsigned degree = 4;
    for (const auto& sector : sectors) {
        degree = std::max(degree, 1 + sector.front().position_.Space().Degree());
    }
    if (!Reconcile(sectors, degree, true)) {
        return {};
    }
    for (auto& sector : sectors) {
        if (!MatchTwists(sector)) {
            return {};
        }
    }
    if (!Reconcile(sectors, degree, false)) {
        return {};
    }
    std::array<Surface, 6> result;
    std::array<Point, 6>   split;
    for (unsigned i = 0; i < 6; ++i) {
        const auto point = rim[i].Point(.5);
        if (!point) {
            return {};
        }
        split[i] = *point;
    }
    for (unsigned i = 0; i < 6; ++i) {
        result[i] = Coons(sectors[i], {split[i], split[(i + 5) % 6]});
        if (!result[i]) {
            return {};
        }
    }
    return result;
}

}
