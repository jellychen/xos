/**
 * @file variable-circular.h
 * @brief Samples synchronized planar rolling profiles before boundary-constrained skinning.
 * @details Adapted from SmCircularCrossSectionFSG::CreateSurfaceFromCurves. See solid/NOTICE.
 */

#ifndef TS_SOLID_BLEND_VARIABLE_CIRCULAR_H
#define TS_SOLID_BLEND_VARIABLE_CIRCULAR_H

#include "variable-arc.h"
#include "solid/curve/curve-values.h"
#include "solid/runtime/work-scope.h"

#include <glm/geometric.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <iterator>
#include <vector>

namespace XOS::TS::Solid::Detail {

/**
 * @brief Section curves and the refined boundary rails in the travel direction.
 */
struct CircularSections {
    std::array<Curve, 2> rails_;
    std::vector<double>  parameters_;
    std::vector<Curve>   curves_;
};

/**
 * @brief Fits both passes of the per-edge cubic circular generator on synchronized rails.
 * @param center Cubic path of the rolling center.
 * @param rails Contact profiles in cross-section order.
 * @param tolerance Active approximation tolerance in model units.
 * @return Sections for skinning or no value on invalid or unsupported frames.
 */
[[nodiscard]] inline std::optional<CircularSections>
MakeCircularSections(const Curve& center, std::array<Curve, 2> rails, double tolerance) {
#if defined(__clang__)
#pragma clang fp contract(off)
#endif
    const auto polynomial = [](const Curve& curve) {
        return curve.Space().Degree() == 3 && curve.Space().IsClamped() &&
               std::ranges::all_of(curve.Controls(), [](const auto& p) { return p.w == 1.; });
    };
    if (!(tolerance > 0.) || !std::isfinite(tolerance) || !polynomial(center) ||
        WorkScope::Cancelled()) {
        return {};
    }
    const auto knots = center.Space().Knots();
    for (const auto& rail : rails) {
        if (!polynomial(rail) || !std::ranges::equal(knots, rail.Space().Knots())) {
            return {};
        }
    }
    CircularSections result{std::move(rails), {}, {}};
    auto&            times = result.parameters_;
    times.reserve(knots.size() / 3 + 4);
    std::unique_copy(knots.begin(), knots.end(), std::back_inserter(times));
    auto insert = [&](double t) {
        for (auto& rail : result.rails_) {
            auto refined = rail.Insert(t);
            if (!refined) {
                return false;
            }
            rail = std::move(*refined);
        }
        times.insert(std::lower_bound(times.begin(), times.end(), t), t);
        return true;
    };
    if (times.size() == 2) {
        const auto third = (times.back() - times.front()) / 3.;
        const auto start = times.front() + third;
        if (!insert(start) || !insert(start + third)) {
            return {};
        }
    } else if (times.size() == 3) {
        const auto i = times[2] - times[1] > times[1] - times[0] ? 2 : 1;
        if (!insert((times[i] + times[i - 1]) / 2.)) {
            return {};
        }
    }

    auto& sections = result.curves_;
    sections.reserve(times.size());
    VariableSections family;
    std::size_t      minimum = Basis::MaxKnots(), maximum = 0;
    for (unsigned pass = 0; pass < 2; ++pass) {
        for (std::size_t i = 0; i < times.size(); ++i) {
            if (WorkScope::Cancelled()) {
                return {};
            }
            const auto t = times[i];
            // The native spatial curves are polynomial. Dividing by the sum of
            // basis coefficients here would change the frame at inserted knots.
            const auto jet =
                CurveDerivatives<glm::dvec3>(center.Space(), center.Controls(), t, 1, true, false);
            const auto a = CurvePoint<glm::dvec3>(
                result.rails_[0].Space(), result.rails_[0].Controls(), t, true, false);
            const auto b = CurvePoint<glm::dvec3>(
                result.rails_[1].Space(), result.rails_[1].Controls(), t, true, false);
            if (!jet || !a || !b) {
                return {};
            }
            const auto origin = jet->front();
            const auto x = *a - origin, y = *b - origin;
            const auto r = glm::length(x), s = glm::length(y);
            const auto gap   = std::abs(r - s);
            const bool point = glm::distance(*a, *b) < tolerance;
            // Large radial errors require the separate fair-derivative generator.
            if (!point && (r < 1.e-12 || s < 1.e-12 || gap > r / 10. ||
                           (gap > 1.e-8 && gap >= 4. * tolerance))) {
                return {};
            }
            if (pass) {
                auto& section = sections[i];
                if (point || gap >= tolerance) {
                    for (std::size_t j = 1; j + 1 < maximum; ++j) {
                        auto refined = section.Insert(double(j) / double(maximum - 1));
                        if (!refined) {
                            return {};
                        }
                        section = std::move(*refined);
                    }
                } else if (section.Controls().size() != maximum + 2) {
                    auto fit = family.Contact(origin, x, y);
                    if (!fit) {
                        return {};
                    }
                    section = std::move(*fit);
                }
                continue;
            }

            auto arc = point ? Curve::Line(*a, *a) : VariableSections{}.Contact(origin, x, y);
            if (!arc) {
                return {};
            }
            const auto count = point ? std::size_t{2} : arc->Controls().size() - 2;
            if (!point && count > maximum && !family.Include(x, y)) {
                return {};
            }
            minimum = std::min(minimum, count);
            maximum = std::max(maximum, count);
            if (!point && gap > 1.e-8) {
                const auto              controls = arc->Controls();
                std::vector<glm::dvec4> polygon(controls.begin(), controls.end());
                polygon.front() = {*a, 1.};
                polygon.back()  = {*b, 1.};
                arc             = Curve::Adopt(Basis(arc->Space()), std::move(polygon));
                if (!arc) {
                    return {};
                }
            }
            sections.push_back(std::move(*arc));
        }
        if (minimum == maximum) {
            break;
        }
    }
    return result;
}

}

#endif
