/**
 * @file face-projection.cc
 * @brief Solves SolidCore bounded nearest queries with worker-local SMLib tensor evaluation.
 * @details Adapted from face_evaluation and from_parameters. See solid/NOTICE.
 */

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

#include "face-projection.h"

#include "solid/execution.h"
#include "solid/nurbs/homogeneous.h"
#include "solid/surface/tensor-evaluator.h"

#include <cmath>
#include <limits>
#include <glm/common.hpp>
#include <glm/geometric.hpp>

namespace XOS::TS::Solid {

namespace {

/**
 * @brief Tests both coordinates before they enter the parameter clamp.
 * @param uv Parameters or interval ends.
 * @return True for a finite pair.
 */
bool ValidPair(glm::dvec2 uv) noexcept {
    return std::isfinite(uv.x) && std::isfinite(uv.y);
}

/**
 * @brief Keeps axes already unit to the placement tolerance.
 * @param axis Direction of a plane parameter.
 * @return Physical length per chart unit.
 */
double AxisScale(glm::dvec3 axis) noexcept {
    const double square = glm::dot(axis, axis);
    return std::abs(square - 1.) <= 1.e-14 ? 1. : std::sqrt(square);
}

}

/**
 * @brief Retains the input chart and converts plane limits to placement units.
 * @param surface Shared support, with finite independent axes for planes.
 * @param bounds Requested parameter intervals inside the support.
 * @return A solver or no value for an invalid support or range.
 */
std::optional<FaceProjection> FaceProjection::Create(
    const Surface&                   surface,
    const std::array<glm::dvec2, 2>& bounds) {
    if (!surface) {
        return {};
    }
    FaceProjection chart;
    chart.surface_ = surface;
    if (const auto* plane = std::get_if<PlaneForm>(surface.Form())) {
        /*
         * A canonical placement only accepts square axes to dot product roundoff.
         */
        constexpr double kRound = 1.5 * std::numeric_limits<double>::epsilon();
        constexpr double kGamma = kRound / (1. - kRound);
        const auto       u = plane->du_, v = plane->dv_;
        if (std::abs(glm::dot(u, v)) > kGamma * glm::length(u) * glm::length(v)) {
            return {};
        }
        chart.scale_ = {AxisScale(u), AxisScale(v)};
        if (!ValidPair(chart.scale_) || chart.scale_.x <= 0. || chart.scale_.y <= 0.) {
            return {};
        }
        if (chart.scale_ != glm::dvec2(1.)) {
            chart.surface_ =
                Surface::Plane({plane->origin_, u / chart.scale_.x, v / chart.scale_.y});
            if (!chart.surface_) {
                return {};
            }
        }
    }

    /*
     * Keep the midpoint round trip through the public chart, including its rounding.
     */
    for (int i = 0; i < 2; ++i) {
        const auto&  domain = surface.Domain().range_[i];
        const auto   span   = bounds[i];
        const double scale  = chart.scale_[i];
        if (domain && (span.x < domain->x || span.y > domain->y)) {
            return {};
        }
        const auto range = span * scale;
        if (!ValidPair(range) || !(range.x < range.y)) {
            return {};
        }
        chart.low_[i]    = range.x;
        chart.high_[i]   = range.y;
        chart.middle_[i] = .5 * (range.x / scale + range.y / scale);
    }
    return chart;
}

/**
 * @brief Holds a worker's span cache while borrowing an immutable projection chart.
 */
struct FaceProjection::Solver {
    /**
     * @brief Shared parameters and private active control block.
     */
    const FaceProjection&                  chart_;
    std::optional<Detail::TensorEvaluator> tensor_;

    /**
     * @brief Binds the retained tensor without copying its controls.
     * @param chart Valid for this worker's lifetime.
     */
    explicit Solver(const FaceProjection& chart) noexcept : chart_(chart) {
        if (const auto* net = chart.surface_.ControlNet()) {
            tensor_.emplace(*net);
        }
    }

    /**
     * @brief Evaluates the second derivatives in the kernel chart.
     * @param uv Clamped parameters.
     * @return Point and partials or no value on evaluation failure.
     */
    std::optional<SurfaceJet> Jet(glm::dvec2 uv) noexcept {
        return tensor_ ? tensor_->NonzeroTangents(uv) : chart_.surface_.Jet(uv.x, uv.y);
    }

    /**
     * @brief Applies the bounded Newton step with the original metric fallback.
     * @param point World target.
     * @param guess Initial parameters in the public chart.
     * @param first Optional cached initial jet at the same start.
     * @return Local projection or a failure with the attempted step count.
     */
    SurfacePoint Solve(glm::dvec3 point, glm::dvec2 guess, const SurfaceJet* first) noexcept {
        if (!Detail::Finite(point) || !ValidPair(guess)) {
            return {};
        }
        constexpr double kEpsilon = std::numeric_limits<double>::epsilon();
        double           last     = std::numeric_limits<double>::infinity();
        auto             uv       = glm::clamp(guess * chart_.scale_, chart_.low_, chart_.high_);
        SurfacePoint     result;
        result.status_ = ProjectionStatus::EVALUATION;
        for (unsigned step = 1; step <= 64; ++step) {
            result.steps_        = step;
            const auto evaluated = first ? std::nullopt : Jet(uv);
            if (!first && !evaluated) {
                return result;
            }
            const auto& d = first ? *first : *evaluated;
            first         = nullptr;

            /*
             * Use the distance Hessian when positive definite. A singular metric
             * after fallback cannot determine a unique step.
             */
            const auto   r  = d.point_ - point;
            const double fu = glm::dot(r, d.du_), fv = glm::dot(r, d.dv_);
            const double uu = glm::dot(d.du_, d.du_), uvDot = glm::dot(d.du_, d.dv_),
                         vv = glm::dot(d.dv_, d.dv_);
            double a = uu + glm::dot(r, d.duu_), b = uvDot + glm::dot(r, d.duv_),
                   c   = vv + glm::dot(r, d.dvv_);
            double det = a * c - b * b;
            if (!(det > 0. && a > 0. && std::isfinite(det))) {
                a   = uu;
                b   = uvDot;
                c   = vv;
                det = a * c - b * b;
            }
            if (!(det > 0. && std::isfinite(det))) {
                result.status_ = ProjectionStatus::DEGENERATE;
                return result;
            }
            const glm::dvec2 delta{-(c * fu - b * fv) / det, -(a * fv - b * fu) / det};
            const auto       next = glm::clamp(uv + delta, chart_.low_, chart_.high_);
            if (!ValidPair(next)) {
                return result;
            }
            const auto   relative = glm::abs(next - uv) / (1. + glm::abs(uv));
            const double size     = std::max(relative.x, relative.y);
            uv                    = next;
            if (size <= 4. * kEpsilon || (size <= std::sqrt(kEpsilon) && size >= .5 * last)) {
                /*
                 * The converged position uses the point path, even for a zero update.
                 */
                glm::dvec3 position;
                if (tensor_) {
                    if (!tensor_->Position(uv, position)) {
                        return result;
                    }
                } else {
                    const auto value = chart_.surface_.Point(uv.x, uv.y);
                    if (!value) {
                        return result;
                    }
                    position = *value;
                }
                const double distance = glm::length(position - point);
                if (!std::isfinite(distance)) {
                    return result;
                }
                return {ProjectionStatus::SUCCESS, uv / chart_.scale_, position, distance, step};
            }
            last = size;
        }
        result.status_ = ProjectionStatus::NOT_CONVERGED;
        return result;
    }

    /**
     * @brief Reuses one initial jet and one span cache per independent range.
     * @param chart Retained parameterization.
     * @param points Ordered targets, valid until the batch completes.
     * @param guesses Empty for a shared midpoint or one guess per target.
     * @param store Writes one disjoint output slot per index.
     */
    static void Batch(
        const FaceProjection&       chart,
        std::span<const glm::dvec3> points,
        std::span<const glm::dvec2> guesses,
        const auto&                 store) {
        Detail::ForRows(
            points.size(),
            chart.surface_.ControlNet() ? 128 : 1024,
            [&](std::size_t begin, std::size_t end) {
                Solver     solver(chart);
                const auto middle = chart.middle_;
                const bool shared = guesses.empty() && end - begin > 1 && ValidPair(middle);
                const auto first =
                    shared ? solver.Jet(glm::clamp(middle * chart.scale_, chart.low_, chart.high_))
                           : std::nullopt;

                /*
                 * A failed first evaluation depends only on the chart. Preserve
                 * input validation precedence even when sharing that failure.
                 */
                if (shared && !first) {
                    SurfacePoint failure;
                    failure.status_ = ProjectionStatus::EVALUATION;
                    failure.steps_  = 1;
                    for (auto i = begin; i < end; ++i) {
                        store(i, Detail::Finite(points[i]) ? failure : SurfacePoint{});
                    }
                    return;
                }
                for (auto i = begin; i < end; ++i) {
                    const auto guess = guesses.empty() ? middle : guesses[i];
                    store(i, solver.Solve(points[i], guess, first ? &*first : nullptr));
                }
            });
    }
};

/**
 * @brief Solves one request in a private evaluation workspace.
 * @param point Target in model units.
 * @param guess Optional initial face parameters.
 * @return Settled point or failure.
 */
SurfacePoint FaceProjection::Closest(glm::dvec3 point, std::optional<glm::dvec2> guess)
    const noexcept {
    return Solver(*this).Solve(point, guess.value_or(middle_), nullptr);
}

/**
 * @brief Writes all local results in request order.
 * @param points World targets.
 * @param results Caller-owned records, one per target.
 * @param guesses One optional array of starting parameters.
 * @return False on mismatched lengths before any write.
 */
bool FaceProjection::Closest(
    std::span<const glm::dvec3> points,
    std::span<SurfacePoint>     results,
    std::span<const glm::dvec2> guesses) const {
    if (points.size() != results.size() || (!guesses.empty() && points.size() != guesses.size())) {
        return false;
    }
    Solver::Batch(
        *this, points, guesses, [&](std::size_t i, const SurfacePoint& hit) { results[i] = hit; });
    return true;
}

/**
 * @brief Writes only successful positions and clears failed slots.
 * @param points World targets.
 * @param results One optional position per request.
 * @return False on mismatched lengths before any write.
 */
bool FaceProjection::Points(
    std::span<const glm::dvec3>          points,
    std::span<std::optional<glm::dvec3>> results) const {
    if (points.size() != results.size()) {
        return false;
    }
    Solver::Batch(*this, points, {}, [&](std::size_t i, const SurfacePoint& hit) {
        results[i] = hit ? std::optional(hit.point_) : std::nullopt;
    });
    return true;
}

}
