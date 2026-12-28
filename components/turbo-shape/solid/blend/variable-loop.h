/**
 * @file variable-loop.h
 * @brief Projects the spatial edge uses of a variable-radius band in physical coordinates.
 * @details Adapted from SmEdgeuse::CreateUVTrimCurve and SmFace::ShrinkGeometry. See solid/NOTICE.
 */

#ifndef TS_SOLID_BLEND_VARIABLE_LOOP_H
#define TS_SOLID_BLEND_VARIABLE_LOOP_H

#include "variable-chart.h"
#include "solid/query/drop-iso.h"
#include "solid/query/drop-loop.h"
#include "solid/query/drop-schedule.h"
#include "solid/runtime/work-scope.h"

#include <array>
#include <cmath>

namespace XOS::TS::Solid::Detail {

/**
 * @brief Topological start vertex and its allowed spatial gap, before UV projection.
 */
struct VariableCorner {
    glm::dvec3 point_;
    double     tolerance_;
};

/**
 * @brief Borrowed edge and its directed topological use on the upward face.
 */
struct VariableEdgeUse {
    const Curve*                  curve_;
    glm::dvec2                    interval_;
    double                        tolerance_;
    bool                          reversed_;
    std::optional<VariableCorner> start_         = {};
    double                        edgeTolerance_ = 0.;
};

/**
 * @brief Projects each spatial edge without assuming that its entire curve is in use.
 * @param support Untrimmed or restricted tensor support.
 * @param u Current longitudinal face bounds.
 * @param uses Ordered spatial edges, with a missing side permitted at a pole.
 * @return UV curves in edge order or no value on any incomplete projection.
 */
[[nodiscard]] inline std::optional<std::vector<Curve>>
ProjectVariableEdges(const Surface& support, glm::dvec2 u, std::span<const VariableEdgeUse> uses) {
    const auto* net = support.ControlNet();
    if (!net || uses.size() < 3 || uses.size() > 4 || !(u.x < u.y) || WorkScope::Cancelled()) {
        return {};
    }
    const auto natural = net->basis_[0].Range(), v = net->basis_[1].Range();
    if (!(natural.x <= u.x && u.y <= natural.y)) {
        return {};
    }
    std::vector<Curve> trims;
    trims.reserve(uses.size());
    double                         previous = 0.;
    std::optional<glm::dvec2>      tolerance;
    std::optional<TensorEvaluator> seam;
    for (const auto& use : uses) {
        if (!use.curve_ || !(use.tolerance_ > 0.) || !std::isfinite(use.tolerance_) ||
            WorkScope::Cancelled()) {
            return {};
        }
        if (use.tolerance_ != previous) {
            tolerance = DropSchedule::Tolerance(support, use.tolerance_);
            if (!tolerance) {
                return {};
            }
            previous = use.tolerance_;
        }
        auto curve = DropSchedule::Project(
            support,
            *use.curve_,
            use.interval_,
            {u.x, v.x},
            {u.y, v.y},
            *tolerance,
            use.tolerance_);
        if (!curve) {
            return {};
        }
        if (curve->Controls().size() == 2 && u == natural) {
            if (!seam) {
                seam.emplace(*net, TensorEvaluator::Form::Polynomial);
            }
            auto& patch = *seam;
            if (auto opposite = DropIso::Opposite(patch, *use.curve_, *curve, use.tolerance_)) {
                const auto pick = DropIso::SelectSeam(
                    patch, *use.curve_, *curve, opposite->line_, use.reversed_, use.tolerance_);
                if (!pick) {
                    return {};
                }
                if (pick->opposite_) {
                    curve = std::move(opposite->line_);
                }
            }
        }
        trims.push_back(std::move(*curve));
    }
    return trims;
}

/**
 * @brief Creates initial trims with the corner pass of CalculateUVDomainFromUVTrimCurves.
 * @details The integration path consumes already cached edge drops and skips this pass.
 * @param support Uncut support.
 * @param u Face interval before restriction.
 * @param uses Oriented spatial edges and start vertices.
 * @return Complete candidate or no value if any corner operation fails.
 */
[[nodiscard]] std::optional<std::vector<Curve>> ProjectVariableBoundary(
    const Surface&                   support,
    glm::dvec2                       u,
    std::span<const VariableEdgeUse> uses);

/**
 * @brief Reprojects the final spatial uses and requires closure before integration.
 * @param chart Trimmed support with its actual face domain.
 * @param uses Ordered uses after the spatial curves have been trimmed.
 * @return Oriented closed UV loop or no value for a failed drop or open join.
 */
[[nodiscard]] inline std::optional<std::vector<Curve>> VariableLoop(
    const VariableChart&             chart,
    std::span<const VariableEdgeUse> uses) {
    const auto trims = ProjectVariableEdges(chart.support_, chart.range_, uses);
    if (!trims) {
        return {};
    }
    std::array<DropLoop, 4> directed{};
    for (std::size_t i = 0; i < uses.size(); ++i) {
        directed[i] = {&(*trims)[i], uses[i].reversed_};
    }
    return DropLoop::Orient(chart.support_, std::span(directed).first(uses.size()));
}

}

#endif
