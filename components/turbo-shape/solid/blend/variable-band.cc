/**
 * @file variable-band.cc
 * @brief Fits common-knot cubic rails and interior sections of a variable-radius band.
 * @details Adapted from SMLib SmCircularCrossSectionFSG and N_CreateSkinSrfBoundaryContinuity.
 * See solid/NOTICE.
 */

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

#include "variable-band.h"

#include "variable-trace.h"
#include "variable-chart.h"
#include "solid/construct/skin.h"
#include "solid/nurbs/interpolate.h"
#include "solid/runtime/work-scope.h"

#include <algorithm>
#include <cmath>
#include <iterator>
#include <glm/geometric.hpp>

namespace XOS::TS::Solid::Detail {
namespace {

using Pair    = glm::dvec2;
using Point   = glm::dvec3;
using Samples = std::span<const VariableStation>;

/**
 * @brief Forms the three-control increments of each cubic contact span.
 * @param trace Centerline samples including both extensions.
 * @return Axial coordinate followed by the two transverse contact coordinates.
 */
std::optional<Curve> Hermite(Samples trace) {
    std::vector<double>     knots;
    std::vector<glm::dvec4> poles;
    knots.reserve(3 * trace.size() + 2);
    poles.reserve(3 * trace.size() - 2);
    knots.push_back(trace.front().parameter_);
    for (std::size_t i = 0; i < trace.size(); ++i) {
        const auto& p = trace[i];
        knots.insert(knots.end(), 3, p.parameter_);
        if (i) {
            const auto& prev = trace[i - 1];
            const auto  span = p.parameter_ - prev.parameter_;
            poles.emplace_back(prev.RailControl(span), 1.);
            poles.emplace_back(p.RailControl(-span), 1.);
        }
        poles.emplace_back(p.point_, p.point_.y, 1.);
    }
    knots.push_back(trace.back().parameter_);
    auto space = Basis::Adopt(3, std::move(knots));
    if (!space) {
        return {};
    }
    return Curve::Adopt(std::move(*space), std::move(poles));
}

/**
 * @brief Fits the two independent coordinates shared by every interior section control.
 * @param trace All samples including both extensions.
 * @param rail Contact curve, refined with simple knots for undersampled traces.
 * @return Cubic interpolant over the full trace.
 */
std::optional<Curve> Interior(Samples trace, Curve& rail) {
    std::vector<double> parameters;
    std::vector<Point>  values;
    parameters.reserve(std::max<std::size_t>(4, trace.size()));
    values.reserve(std::max<std::size_t>(4, trace.size()));
    for (const auto& p : trace) {
        parameters.push_back(p.parameter_);
        values.emplace_back(p.point_, 0.);
    }
    /*
     * CreateSurfaceFromCurves needs four cross sections. Refine the existing
     * cubic without introducing new Hermite breaks or changing the centerline.
     */
    if (trace.size() < 4) {
        const auto third = (parameters.back() - parameters.front()) / 3.;
        while (parameters.size() < 4) {
            const auto i =
                trace.size() == 2
                    ? parameters.size() - 1
                    : (parameters[1] - parameters[0] >= parameters[2] - parameters[1] ? 1u : 2u);
            const auto t       = trace.size() == 2 ? parameters[i - 1] + third
                                                   : .5 * (parameters[i - 1] + parameters[i]);
            auto       refined = rail.Insert(t);
            if (!refined) {
                return {};
            }
            rail         = std::move(*refined);
            const auto p = rail.Point(t);
            if (!p) {
                return {};
            }
            parameters.insert(parameters.begin() + i, t);
            values.insert(values.begin() + i, Point(p->x, p->y, 0.));
        }
    }
    std::vector<double> knots(4, parameters.front());
    knots.reserve(parameters.size() + 4);
    for (std::size_t i = 1; i + 3 < parameters.size(); ++i) {
        const auto average   = (parameters[i] + parameters[i + 1] + parameters[i + 2]) / 3.;
        const auto tolerance = 1.e-12 * (parameters.back() - parameters.front());
        knots.push_back(
            std::abs(average - parameters[i + 1]) < tolerance ? parameters[i + 1] : average);
    }
    knots.insert(knots.end(), 4, parameters.back());
    const auto basis = Basis::Adopt(3, std::move(knots));
    if (!basis) {
        return {};
    }
    return InterpolateCurveAt(values, {*basis, parameters});
}

/**
 * @brief Refines one cubic coordinate pair into the shared strip space in a single pass.
 * @param curve Contact or interior curve over the extended domain.
 * @param target Unified basis, including both curves' knot multiplicities.
 * @param scratch Reusable sorted insertion buffer.
 * @param out Destination row with the target number of poles.
 * @return False if refinement fails or is cancelled.
 */
bool Align(
    const Curve&          curve,
    const Basis&          target,
    std::vector<double>&  scratch,
    std::span<glm::dvec4> out) {
    if (WorkScope::Cancelled()) {
        return false;
    }
    const auto source = curve.Space().Knots();
    scratch.clear();
    scratch.reserve(target.Count() - curve.Space().Count());
    std::ranges::set_difference(target.Knots(), source, std::back_inserter(scratch));
    return RefineSkinRow(curve.Controls(), source, scratch, target, out);
}

/**
 * @brief Scales each unit-section control by its rail or interior ordinate after knot unification.
 * @param rail Axial position and radius along the boundaries.
 * @param inside Corresponding fit for interior controls.
 * @param section Relative section at unit radius.
 * @param a Start point of the spine.
 * @param b End point of the spine.
 * @return Smoothed tensor including both extensions.
 */
Surface Skin(const Curve& rail, const Curve& inside, const Curve& section, Point a, Point b) {
    const auto          axis = glm::normalize(b - a);
    const auto          u = rail.Space().Knots(), interior = inside.Space().Knots();
    std::vector<double> knots;
    knots.reserve(u.size() + interior.size());
    std::ranges::set_union(u, interior, std::back_inserter(knots));
    auto basis = Basis::Adopt(3, std::move(knots));
    if (!basis) {
        return {};
    }
    const auto              count = basis->Count();
    std::vector<glm::dvec4> rows(2 * count);
    const auto          outer = std::span(rows).first(count), inner = std::span(rows).last(count);
    std::vector<double> scratch;
    if (!Align(rail, *basis, scratch, outer) || !Align(inside, *basis, scratch, inner)) {
        return {};
    }
    const auto              profile = section.Controls();
    std::vector<glm::dvec4> poles;
    poles.reserve(count * profile.size());
    for (std::size_t v = 0; v < profile.size(); ++v) {
        const auto controls = v == 0 || v + 1 == profile.size() ? outer : inner;
        const auto radius   = Point(profile[v]);
        for (const auto& p : controls) {
            // The outward section starts on the opposite support. Interior rows
            // keep their interpolated radius and the last row uses the clipped rail.
            const auto distance = v == 0 ? p.z : p.y;
            poles.emplace_back(a + p.x * axis + distance * radius, 1.);
        }
    }
    const auto skin = Surface::Nurbs(Tensor{
        {std::move(*basis), section.Space()},
        std::move(poles)
    });
    if (!skin || count == rail.Space().Count()) {
        return skin;
    }
    /*
     * Each original station protects its entire multiplicity. Only knots introduced
     * by interior interpolation are eligible, including those beyond the cap cuts.
     */
    return skin.RemoveKnotsConstrained(kVariableApproximation, u, {}, 0);
}

/**
 * @brief Clips at two protected cubic breaks and maps the retained interval to the law.
 * @param net Smoothed tensor including extensions.
 * @param section Relative section at unit radius.
 * @param a Start of the physical spine.
 * @param b End of the physical spine.
 * @param domain Public parameter interval of the strip.
 * @param caps Stations from the first cut to the second, inclusive.
 * @return Bounded tensor with exact terminal sections or an empty handle on foldback.
 */
Surface Clip(const Tensor& net, const Curve& section, Point a, Point b, Pair domain, Samples caps) {
    const auto knots = net.basis_[0].Knots();
    const auto lo = caps.front().parameter_, hi = caps.back().parameter_;
    const auto left  = std::ranges::equal_range(knots, lo);
    const auto right = std::ranges::equal_range(knots, hi);
    if (left.size() < 3 || right.size() < 3 || !(hi > lo)) {
        return {};
    }
    /*
     * Each cut already has multiplicity three or a clamped endpoint. The adjacent
     * spans share exactly one pole, so no further knot insertion is necessary.
     */
    const auto          start = static_cast<std::size_t>(left.end() - knots.begin()) - 4;
    const auto          count = static_cast<std::size_t>(right.begin() - knots.begin()) - start;
    std::vector<double> normalized;
    normalized.reserve(count + 4);
    normalized.insert(normalized.end(), 4, domain.x);
    for (auto it = left.end(); it != right.begin(); ++it) {
        normalized.push_back(domain.x + (domain.y - domain.x) * ((*it - lo) / (hi - lo)));
    }
    normalized.insert(normalized.end(), 4, domain.y);
    auto basis = Basis::Adopt(3, std::move(normalized));
    if (!basis) {
        return {};
    }
    const auto              profile = section.Controls();
    const auto              length  = glm::length(b - a);
    const auto              axis    = (b - a) / length;
    std::vector<glm::dvec4> poles;
    poles.reserve(count * profile.size());
    for (std::size_t v = 0; v < profile.size(); ++v) {
        const auto radius = Point(profile[v]);
        const auto first  = v * net.basis_[0].Count() + start;
        poles.emplace_back(a + caps.front().point_.y * radius, 1.);
        double previous = 0.;
        for (std::size_t i = 1; i + 1 < count; ++i) {
            const auto& pole = net.controls_[first + i];
            const auto  d    = Point(pole) - a;
            const auto  x    = glm::dot(d, axis);
            if (!(glm::dot(d - x * axis, radius) >= 0. && x >= previous && x <= length)) {
                return {};
            }
            poles.push_back(pole);
            previous = x;
        }
        poles.emplace_back(b + caps.back().point_.y * radius, 1.);
    }
    return Surface::Nurbs(Tensor{
        {std::move(*basis), section.Space()},
        std::move(poles)
    });
}

}

Surface VariableBand(
    const Curve&        law,
    const Curve&        section,
    Point               a,
    Point               b,
    double              metric,
    double              width,
    bool                normalized,
    std::optional<Pair> edge,
    VariableChart*      chart,
    bool                cumulative) {
    const auto trace =
        TraceVariableBand(law, section, a, b, metric, width, normalized, edge, cumulative);
    return FitVariableBand(trace, section, a, b, edge.value_or(law.Space().Range()), chart);
}

std::vector<VariableStation> TraceVariableBand(
    const Curve&        law,
    const Curve&        section,
    Point               a,
    Point               b,
    double              metric,
    double              width,
    bool                normalized,
    std::optional<Pair> edge,
    bool                cumulative,
    bool                capStep) {
    const auto length = glm::length(b - a);
    if (!(length > 0. && metric > 1.) || section.Controls().empty()) {
        return {};
    }
    // The two unit-radius contacts enclose the bisector. Their sum is
    // 2 (1 - 1 / metric) times the center displacement.
    const auto contacts = Point(section.Controls().front()) + Point(section.Controls().back());
    const glm::dmat3 frame{(b - a) / length, contacts / (2. * (1. - 1. / metric)), a};
    return VariableTrace(law, length, metric, width, normalized, edge, frame, cumulative, capStep);
}

Surface FitVariableBand(
    Samples        trace,
    const Curve&   section,
    Point          a,
    Point          b,
    Pair           range,
    VariableChart* chart) {
    const auto length = glm::length(b - a);
    if (trace.size() < 2 || section.Controls().empty() || !(length > 0.)) {
        return {};
    }
    const auto start = std::ranges::find_if(trace, [](const auto& p) { return p.point_.x == 0.; });
    const auto end =
        std::ranges::find_if(trace, [length](const auto& p) { return p.point_.x == length; });
    if (start >= end || end == trace.end()) {
        return {};
    }
    auto rail = Hermite(trace);
    if (!rail) {
        return {};
    }
    auto inside = Interior(trace, *rail);
    if (!inside) {
        return {};
    }
    const auto skin = Skin(*rail, *inside, section, a, b);
    if (!skin || WorkScope::Cancelled()) {
        return {};
    }
    if (chart) {
        chart->support_  = skin.ReversedChecked(1);
        chart->range_    = {start->parameter_, end->parameter_};
        chart->contacts_ = chart->range_;
        if (!chart->support_) {
            return {};
        }
    }
    return Clip(*skin.ControlNet(), section, a, b, range, {start, end + 1});
}
}
