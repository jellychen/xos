/**
 * @file variable-trace.cc
 * @brief Marches the centerline of a straight variable-radius blend between two planes.
 * @details Adapted from SMLib SmFilletIntersector, SmFilletSolver, SmLocalSolveNd and
 * SmExtent2d::ClipLine2d. See solid/NOTICE.
 */

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

#include "variable-trace.h"
#include "solid/nurbs/basis-rows.h"
#include "solid/nurbs/homogeneous.h"
#include "solid/runtime/work-scope.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <numbers>
#include <type_traits>
#include <utility>

namespace XOS::TS::Solid::Detail {
namespace {

using Pair    = glm::dvec2;
using Station = VariableStation;

constexpr double      kGrowth = 1.5;
constexpr double      kAngle  = std::numbers::pi / 9.;
constexpr double      kDelta  = 1.e-5;
constexpr std::size_t kLimit  = 5000;

/**
 * @brief Tracks planar offset intersections in spine and rail coordinates.
 */
class March {
public:

    /**
     * @brief Binds a physical interval to the native spline without clamping extrapolated
     * parameters.
     * @param law Polynomial radius law.
     * @param length Physical edge length.
     * @param metric Squared norm of the unit-radius center.
     * @param width Common contact domain measured in radii.
     * @param normalized Whether support UVs are expressed on the unit square.
     * @param range Parameter interval of this edge within the complete chain law.
     * @param frame Map from axial coordinate, radius and one to the world center.
     * @param cumulative Rebuild trace parameters at each change of traversal direction.
     * @param capStep Test initial offset residuals and clipped outward trials at physical
     * endpoints.
     */
    March(
        const Curve&      law,
        double            length,
        double            metric,
        double            width,
        bool              normalized,
        Pair              range,
        const glm::dmat3& frame,
        bool              cumulative = false,
        bool              capStep    = false)
        : law_(law),
          length_(length),
          metric_(metric),
          width_(width),
          adjustment_(
              normalized ? (metric - 1.) * (1. - (length / width) * (length / width)) + 1. : 1.),
          cumulative_(cumulative),
          capStep_(capStep),
          frame_(frame),
          range_(range),
          split_(normalized && range != law.Space().Range()),
          degree_(
              std::ranges::all_of(
                  law.Controls(),
                  [](const auto& p) { return p.w == 1. && p.y == 0. && p.z == 0.; })
                  ? law.Space().Degree()
                  : 0) {
    }

    /**
     * @brief Collects the two traces around the first through point and balances the union.
     * @return Full-domain trace, or an empty list on numerical failure.
     */
    std::vector<Station> Run() const {
        auto first = Sample(0.);
        if (!first) {
            return {};
        }
        std::vector<Station> stations{*first};
        const bool           extend = range_.x == law_.Space().Range().x && first->point_.y != 0.;
        if (extend && cumulative_) {
            if (!Advance(stations, 1.)) {
                return {};
            }
            ReverseVariableTrace(stations);
            if (!Advance(stations, -1.)) {
                return {};
            }
            ReverseVariableTrace(stations);
        } else {
            if (extend && !Advance(stations, -1.)) {
                return {};
            }
            std::ranges::reverse(stations);
            if (!Advance(stations, 1.)) {
                return {};
            }
            const auto origin = stations.front().parameter_;
            for (auto& p : stations) {
                p.parameter_ -= origin;
            }
        }
        auto result = Balance(std::move(stations));

        // Only the two discarded tails can reverse after midpoint insertion.
        // Never allow a reversed interval to touch or cross a physical cap.
        for (std::size_t i = 1; i < result.size(); ++i) {
            const auto a = result[i - 1].point_.x;
            const auto b = result[i].point_.x;
            if (!std::isfinite(a) || !std::isfinite(b) ||
                !(a < b || (a < 0. && b < 0.) || (a > length_ && b > length_))) {
                return {};
            }
        }
        return result;
    }

private:

    /**
     * @brief Computes a metric product in the centerline or the projected rail plane.
     * @param a First vector.
     * @param b Second vector.
     * @param projection One for a rail, zero for the centerline.
     * @return Physical dot product.
     */
    double Dot(Pair a, Pair b, double projection = 0.) const {
        return a.x * b.x + (metric_ - projection) * a.y * b.y;
    }

    /**
     * @brief Maps axial distance to a law coordinate with end-polynomial continuation.
     * @param z Axial coordinate.
     * @return Native parameter.
     */
    double Map(double z) const {
        return z == length_ ? range_.y : range_.x + (range_.y - range_.x) * (z / length_);
    }

    /**
     * @brief Evaluates the scalar profile in the same homogeneous order as Curve::Jet.
     * @param t Native parameter, including polynomial continuation.
     * @return Radius and native derivative, or no value at a singular span.
     */
    std::optional<Pair> RadiusJet(double t) const {
        if (!std::isfinite(t)) {
            return {};
        }
        const auto& space = law_.Space();

        // RadiusSpline stores unit weights. Keep the denominator recurrence because
        // the floating point basis sum need not equal one during extrapolation.
        const auto reduce = [&]<int Degree>() -> std::optional<Pair> {
            const auto                            span = space.Span(t);
            std::array<std::array<double, 17>, 3> rows;
            if (!FillKnotRows<true, false>(
                    space.Knots(), std::integral_constant<int, Degree>{}, span, t, rows)) {
                return {};
            }
            Pair weights(0.);
            for (int i = 0; i <= Degree; ++i) {
                weights += Pair(rows[0][i], rows[1][i]);
            }
            if (!CanDivide(weights.x)) {
                return {};
            }

            // Accumulate in ascending pole order and retain only X.
            const auto poles = law_.Controls().subspan(span - Degree);
            Pair       result(0.);
            for (int i = 0; i <= Degree; ++i) {
                const auto value      = rows[0][i] / weights.x;
                const auto derivative = (rows[1][i] - weights.y * value) / weights.x;
                result += Pair(value, derivative) * poles[i].x;
            }
            if (!std::isfinite(result.x) || !std::isfinite(result.y)) {
                return {};
            }
            return result;
        };
        switch (degree_) {
        case 1: return reduce.template operator()<1>();
        case 2: return reduce.template operator()<2>();
        case 3: return reduce.template operator()<3>();
        }
        const auto jet = law_.Jet(t, 1);
        if (!jet) {
            return {};
        }
        return Pair{(*jet)[0].x, (*jet)[1].x};
    }

    /**
     * @brief Tests the forward step against the support in normalized UV coordinates.
     * @param distance Axial distance to the support boundary.
     * @return Whether the step exceeds SmExtent2d's clipping tolerance.
     */
    bool Clips(double distance) const noexcept {
        return distance > 1.e-12 && kDelta - distance > length_ * 1.e-10;
    }

    /**
     * @brief Uses the clipped UV displacement for the reverse finite difference.
     * @param z Axial position on the extended spine.
     * @param bound Support boundary reached by the forward step.
     * @param direction Signed orientation toward the active end.
     * @param refining Whether the trace has been reordered for span balancing.
     * @param rail Accepted transverse coordinate if the contact differs from the offset.
     * @return Center and tangent after both offset evaluations.
     */
    std::optional<Station> Boundary(
        double                z,
        double                bound,
        double                direction,
        bool                  refining,
        std::optional<double> rail = {}) const {
        if (!rail) {
            const auto value = law_.Point(Map(z));
            if (!value) {
                return {};
            }
            rail = value->x;
        }
        const auto contact = law_.Point(direction < 0. ? range_.x : range_.y);
        if (!contact) {
            return {};
        }
        const Pair delta{bound - z, contact->x - *rail};
        // After reversal the lower boundary clips the second evaluation.
        // Only a clipped first evaluation changes the opposite step length.
        const auto step =
            refining && direction < 0. ? kDelta : std::sqrt(Dot(delta, delta, adjustment_));
        const auto back = z - direction * step;
        if (!(back >= -.5 * length_ && back <= 1.5 * length_)) {
            return {};
        }
        const auto opposite = law_.Point(Map(back));
        if (!opposite) {
            return {};
        }
        const Pair tangent{1., (contact->x - opposite->x) / (bound - back)};
        const auto norm = std::sqrt(Dot(tangent, tangent));
        if (!std::isfinite(norm)) {
            return {};
        }
        return Station{
            0., {z, *rail},
             tangent / norm
        };
    }

    /**
     * @brief Evaluates and differences two small axial steps, with a one-sided limit at the
     * boundary.
     * @param z Axial coordinate.
     * @param refining Whether the trace is in increasing axial order.
     * @return Sample with the unit tangent in the centerline metric.
     */
    std::optional<Station> Sample(double z, bool refining = false) const {
        const auto low  = std::max(-.5 * length_, z - kDelta);
        const auto high = std::min(1.5 * length_, z + kDelta);
        if (split_ && (low > z - kDelta || high < z + kDelta)) {
            const auto direction = low > z - kDelta ? -1. : 1.;
            const auto bound     = direction < 0. ? low : high;
            if (Clips(std::abs(bound - z))) {
                return Boundary(z, bound, direction, refining);
            }
        }
        const auto a = law_.Point(Map(low)), b = law_.Point(Map(high)), value = law_.Point(Map(z));
        if (!a || !b || !value || !(low < high)) {
            return {};
        }
        // Only the first rail saturates. ComputePointValues averages the two
        // offset points before normalizing the full three-dimensional difference.
        if (!refining && split_ && metric_ == 2. && z > length_ && b->x < -.5 * width_ &&
            a->x >= -.5 * width_) {
            const auto dr   = b->x - a->x;
            const auto dx   = .5 * (b->x - .5 * width_) - a->x;
            const auto dz   = high - low;
            const auto norm = std::sqrt(dz * dz + dx * dx + dr * dr);
            if (!(norm > 0.) || !std::isfinite(norm)) {
                return {};
            }
            return Station{
                0., { z, value->x},
                 Pair{dz,       dx}
                 / norm, dr / norm
            };
        }
        // StepSolve starts along the intersection of the offset normals.
        // At a through point this leaves both rail ordinates unchanged. When
        // the initial residual already passes, ComputePointValues averages
        // the unchanged rail with the new offset instead of correcting it.
        if (capStep_ && split_ && metric_ == 2. && (z == 0. || z == length_)) {
            const auto initial = [&](double x, double radius) {
                const auto gap = std::abs(radius - value->x);
                return gap < 1.e-13 * Scale({x, value->x}) ? (radius + value->x) * .5 : radius;
            };
            const auto forward  = initial(high, b->x);
            const auto backward = initial(low, a->x);
            if (forward != b->x || backward != a->x) {
                const auto tangent = VariableDifference(
                    frame_ * glm::dvec3(high, forward, 1.),
                    frame_ * glm::dvec3(low, backward, 1.),
                    2. * kDelta);
                if (!tangent) {
                    return {};
                }
                return Station{
                    0.,
                    {z, value->x},
                    {glm::dot(*tangent, frame_[0]), glm::dot(*tangent, frame_[1]) / metric_}
                };
            }
        }
        const Pair tangent{1., (b->x - a->x) / (high - low)};
        const auto norm = std::sqrt(Dot(tangent, tangent));
        if (!std::isfinite(norm)) {
            return {};
        }
        return Station{
            0., {z, value->x},
             tangent / norm
        };
    }

    /**
     * @brief Intersects the centerline with a normal plane in axial and radius coordinates.
     * @param origin Point on the cutting plane.
     * @param normal Plane normal before metric scaling.
     * @param refining Whether the trace is in increasing axial order.
     * @return Converged station within the extended spine.
     */
    std::optional<Station> Solve(Pair origin, Pair normal, bool refining = false) const {
        auto z = origin.x;
        for (unsigned i = 0; i < 30; ++i) {
            const auto values = RadiusJet(Map(z));
            if (!values) {
                return {};
            }
            const auto residual = Dot(Pair{z, values->x} - origin, normal);
            const auto slope    = values->y * (range_.y - range_.x) / length_;
            const auto gradient = Dot({1., slope}, normal);
            if (std::abs(gradient) < 1.e-14) {
                return {};
            }
            const auto next = std::clamp(z - residual / gradient, -.5 * length_, 1.5 * length_);
            if (next == z && std::abs(residual) > 1.e-10) {
                return {};
            }
            if (std::abs(next - z) <= 1.e-13 * (1. + std::abs(z))) {
                return Sample(next, refining);
            }
            z = next;
        }
        return {};
    }

    /**
     * @brief Scales the spatial stopping tolerance at the current world center.
     * @param point Axial coordinate and radius.
     * @return One plus the largest absolute Cartesian component.
     */
    double Scale(Pair point) const {
        const auto p = frame_ * glm::dvec3(point, 1.);
        return 1. + std::max({std::abs(p.x), std::abs(p.y), std::abs(p.z)});
    }

    /**
     * @brief Recovers the second transverse component of a unit center tangent.
     * @param tangent Axial and first rail components near the transverse chart boundary.
     * @return Signed derivative on the untrimmed support.
     */
    static double OtherTangent(Pair tangent) {
        return std::copysign(std::sqrt(std::max(0., 1. - glm::dot(tangent, tangent))), tangent.y);
    }

    /**
     * @brief Solves the two orthogonal offset contacts on the extended support.
     * @param origin Predicted axial coordinate and rail coordinate.
     * @param normal Previous unit center tangent.
     * @param offset Predicted coordinate along the first support normal.
     * @param refining Whether midpoint insertion is traversing the curve in increasing order.
     * @param clipped Previous station when the first transverse coordinate reaches its limit.
     * @return Best accepted contact within the extended chart.
     */
    std::optional<Station> Contact(
        Pair           origin,
        Pair           normal,
        double         offset,
        bool           refining = false,
        const Station* clipped  = nullptr) const {
        /**
         * @brief One candidate of the offset solve in physical coordinates.
         */
        struct TrialPoint {
            // First rail UV in distance units, spine distance, law value and axial slope.
            Pair rail_;
            // Second rail coordinate can differ at a transverse limit.
            double other_;
            double spine_;
            double radius_;
            double slope_;

            // Absolute residual sum for ranking and largest component for convergence.
            double error_;
            double peak_;
        };

        // Evaluate the plane, the two transverse gaps, the axial gap and spine constraint.
        const auto correction = clipped ? OtherTangent(normal) - normal.y : 0.;
        const auto evaluate =
            [&](Pair rail, double spine, double other) -> std::optional<TrialPoint> {
            const auto jet = RadiusJet(Map(spine));
            if (!jet) {
                return {};
            }
            const auto radius = jet->x;
            const auto slope  = jet->y * (range_.y - range_.x) / length_;
            const auto plane  = normal.x * (rail.x - origin.x) +
                               normal.y * (rail.y - origin.y + radius - offset) +
                               correction * (radius - offset);
            const auto gap   = std::abs(rail.y - radius);
            const auto axial = std::abs(rail.x - spine);
            const auto error =
                std::abs(plane) + (gap + std::abs(other - radius)) + axial + length_ * axial;
            if (!std::isfinite(error) || !std::isfinite(slope)) {
                return {};
            }
            const auto peak =
                std::max({std::abs(plane), gap, std::abs(other - radius), axial, length_ * axial});
            return TrialPoint{rail, other, spine, radius, slope, error, peak};
        };

        // Keep the initial guess eligible when a clipped Newton step increases the error.
        // StepSolve clips the initial UV guess, but the plane still uses
        // the original step and the final parameter keeps that step.
        auto seed = origin;
        // StepSolve clamps the UV guess after ClipLine2d accepts a small overshoot.
        if (capStep_ && !refining && split_ && metric_ == 2.) {
            seed.x = std::min(seed.x, 1.5 * length_);
        }
        if (clipped) {
            const auto distance = (-.5 * width_ - clipped->point_.y) / normal.y;
            seed                = {clipped->point_.x + distance * normal.x, -.5 * width_};
        }
        auto current = evaluate(seed, seed.x, seed.y);
        if (!current) {
            return {};
        }
        auto     best = *current;
        unsigned hits = 0;
        for (unsigned i = 0; i < 30; ++i) {
            const auto& p = *current;

            // The plane row differentiates only the first support UV. Eliminating the
            // other three increments leaves one slope term here and two in the residual.
            const auto gradient = normal.x + normal.y * p.slope_;
            if (gradient == 0.) {
                break;
            }
            const auto dt = -(normal.x * (p.spine_ - origin.x) +
                              normal.y * (p.radius_ - origin.y + p.radius_ - offset) +
                              correction * (p.radius_ - offset)) /
                            gradient;
            const auto t     = p.spine_ + dt;
            const auto z     = std::clamp(t, -.5 * length_, 1.5 * length_);
            const auto r     = p.radius_ + p.slope_ * dt;
            const auto first = clipped ? std::max(r, -.5 * width_) : r;
            auto       next  = evaluate({z, first}, t, r);
            if (!next) {
                break;
            }

            // Compare independent clipping against scaling every increment to the first hit.
            if (z != t || first != r) {
                const auto step = t - p.rail_.x;
                hits += std::abs(step) > 2.e-3 * length_;
                if (std::abs(step) > 1.e-12) {
                    const auto axial  = (z - p.rail_.x) / step;
                    const auto radial = first != r ? (first - p.rail_.y) / (r - p.rail_.y) : 1.;
                    const auto ratio  = std::min(axial, radial);
                    if (ratio > 0. && ratio < 1. - 1.e-12) {
                        const auto scaled = evaluate(
                            {radial < axial ? p.rail_.x + ratio * step : z,
                             p.rail_.y + ratio * (r - p.rail_.y)},
                            p.spine_ + ratio * dt,
                            p.other_ + ratio * (r - p.other_));
                        if (scaled && scaled->error_ < next->error_) {
                            next = scaled;
                        }
                    }
                }
            }

            // A sufficiently small residual ends the solve. Otherwise retain the best
            // candidate through stagnation or the boundary hit limit.
            if (next->peak_ < 1.e-13 * Scale(next->rail_) || next->error_ < 1.e-24) {
                best = *next;
                break;
            }
            constexpr double kClose = kVariableApproximation / 100.;
            if (i > 2 &&
                ((p.error_ < kClose && next->error_ >= p.error_) ||
                 (p.error_ > kClose && std::abs(next->error_ - p.error_) < p.error_ * 1.e-6))) {
                break;
            }
            if (next->error_ < best.error_) {
                best = *next;
            }
            if (hits > 8) {
                break;
            }
            current = next;
        }
        if (!(best.error_ < kVariableApproximation)) {
            return {};
        }

        // Recompute the clipped finite difference from the accepted rail position.
        const auto bound    = best.rail_.x < 0. ? -.5 * length_ : 1.5 * length_;
        const auto distance = std::abs(bound - best.rail_.x);
        auto       result =
            Clips(distance)
                      ? Boundary(
                      best.rail_.x, bound, best.rail_.x < 0. ? -1. : 1., refining, best.rail_.y)
                      : Sample(best.rail_.x, refining);
        if (result) {
            result->point_.y = best.rail_.y;
            result->contact_ = {best.other_, best.radius_};
        }
        return result;
    }

    /**
     * @brief Retries a failed solve with the plane following the two offset contacts.
     * @param guess Predicted axial coordinate and transverse contact.
     * @return Common axial coordinate and mean rail distance when the adjusted solve succeeds.
     */
    std::optional<Pair> Adjusted(Pair guess) const {
        const auto initial = RadiusJet(Map(guess.x));
        if (!initial) {
            return {};
        }

        // The full planar support in CreatePlaneWith3DCurves spans 1.1 times
        // the bounding diagonal. Work relative to the last edge's lower cap.
        const auto full   = law_.Space().Range();
        const auto total  = length_ * ((full.y - full.x) / (range_.y - range_.x));
        const auto extent = 1.1 * std::hypot(total, width_);
        const auto center = length_ - .5 * total;
        const auto low    = std::max(-.5 * length_, center - extent);
        const auto high   = std::min(1.5 * length_, center + extent);
        if (!std::isfinite(extent) || guess.x > high || guess.x < low) {
            return {};
        }
        // SmFilletSphereSolveENFO::Evaluate uses the first UV pair on both planes
        // when adjusting the constraint. The two axial coordinates run oppositely.
        const auto shift = [&](double z) {
            return .5 * (center + extent * (.5 - z / length_) - z);
        };

        // Axial position and both transverse rail coordinates. Only the latter
        // can hit distinct bounds while both planar contacts share the axis.
        using State      = glm::dvec3;
        const auto error = [&](State p, double radius) {
            return std::abs(shift(p.x)) + std::abs(p.y - radius) + std::abs(p.z - radius);
        };
        State current{guess.x, guess.y, guess.y};
        auto  jet      = *initial;
        auto  best     = current;
        auto  residual = error(best, jet.x);
        for (unsigned i = 0; i < 30; ++i) {
            const auto dz = shift(current.x);
            const auto r  = jet.x + dz * (jet.y * (range_.y - range_.x) / length_);
            if (!std::isfinite(r) || !std::isfinite(dz)) {
                return {};
            }
            const State target{current.x + dz, r, r};
            State       point{
                std::clamp(target.x, low, high),
                std::clamp(r, -.5 * width_, 1.5 * width_),
                std::clamp(r, .5 * width_ - extent, .5 * width_ + extent)};
            auto next = RadiusJet(Map(point.x));
            if (!next) {
                return {};
            }
            auto sum = error(point, next->x);

            // Compare clamping each component with truncating the entire step.
            if (point != target) {
                double scale = 1.;
                for (int axis = 0; axis < 3; ++axis) {
                    const auto d = target[axis] - current[axis];
                    if (d != 0.) {
                        scale = std::min(scale, (point[axis] - current[axis]) / d);
                    }
                }
                if (scale > 0. && scale < 1. - 1.e-12) {
                    const auto scaled = current + scale * (target - current);
                    const auto value  = RadiusJet(Map(scaled.x));
                    if (value && error(scaled, value->x) < sum) {
                        point = scaled;
                        next  = value;
                        sum   = error(point, value->x);
                    }
                }
            }

            current = point;
            jet     = *next;
            if (sum < residual) {
                best     = point;
                residual = sum;
            }
            if (sum < 1.e-13) {
                break;
            }
        }
        if (!(residual < kVariableApproximation)) {
            return {};
        }
        return Pair{best.x, .5 * (best.y + best.z)};
    }

    /**
     * @brief Computes the one-sided center tangent at a clipped support limit.
     * @param end Lower or upper limit of the extended chart.
     * @param direct Use the inward difference for a cap or in-domain chain projection.
     * @return Clipped contact if the inward difference or adjusted-plane retry succeeds.
     */
    std::optional<Station> ClippedEnd(double end, bool direct) const {
        const bool lower = end < 0.;
        const auto full  = law_.Space().Range();
        // Projection is onto the original spine, which can continue beyond
        // this support. The through point shortens the accepted step later.
        const auto cap    = law_.Point(std::clamp(Map(end), full.x, full.y));
        const auto inside = lower ? end + kDelta : end - kDelta;
        if (!cap || inside < -.5 * length_ || inside > 1.5 * length_) {
            return {};
        }
        const auto initial = RadiusJet(Map(inside));
        if (!initial) {
            return {};
        }

        // StepSolve projects the clipped point onto the original finite edge.
        // The inward sample still uses the extrapolated law.
        if (initial->x >= -.5 * width_ && initial->x <= 1.5 * width_) {
            if (!direct) {
                return {};
            }
            const auto limit   = frame_ * glm::dvec3(end, cap->x, 1.);
            const auto inner   = frame_ * glm::dvec3(inside, initial->x, 1.);
            const auto tangent = lower ? VariableDifference(inner, limit, kDelta)
                                       : VariableDifference(limit, inner, kDelta);
            if (!tangent) {
                return {};
            }
            return Station{
                0.,
                {end, cap->x},
                {glm::dot(*tangent, frame_[0]), glm::dot(*tangent, frame_[1]) / metric_}
            };
        }
        if (lower || direct) {
            return {};
        }
        const auto back = Adjusted({end - kDelta, cap->x});
        if (!back || back->x >= end) {
            return {};
        }
        const Pair delta{end - back->x, cap->x - back->y};
        return Station{
            0., {end, cap->x},
             delta / std::sqrt(Dot(delta, delta))
        };
    }

    /**
     * @brief Tests a predicted step, including clipping and snapping to the far through point.
     * @param p Previous station.
     * @param step Signed step in physical length.
     * @param terminal True after clipping to an exterior boundary.
     * @param angle Angle between consecutive centerline tangents.
     * @param raw Optional curve parameter before snapping to a through point.
     * @return Next station if its orientation and distance pass the step policy.
     */
    std::optional<Station> Trial(
        const Station& p,
        double         step,
        bool&          terminal,
        double&        angle,
        double*        raw = nullptr) const {
        const auto guess = p.point_ + step * p.tangent_;
        const auto end   = step < 0. ? -.5 * length_ : 1.5 * length_;
        // ClipLine2d keeps the parameter for an endpoint within
        // SM_EFF_ZERO_SQRT / 10000 of the normalized chart.
        const bool upperTail =
            capStep_ && split_ && metric_ == 2. && step > 0. && p.point_.x > length_;
        terminal = upperTail ? guess.x > end + length_ * 1.e-10 : (end - guess.x) * step <= 0.;

        // A correction can exhaust the iteration budget before reaching the chart boundary.
        // Keep the best rail and spine coordinates throughout the outward march.
        std::optional<Station> q;
        const bool side = split_ && metric_ == 2. && p.point_.x > length_ && step > 0. &&
                          guess.y < -.5 * width_ && p.tangent_.y < 0.;
        if (side) {
            if (terminal) {
                return {};
            }
            const auto value = law_.Point(Map(p.point_.x));
            if (!value) {
                return {};
            }
            const auto ny = OtherTangent(p.tangent_);
            q             = Contact(guess, p.tangent_, value->x + step * ny, false, &p);
            terminal      = true;
        } else if (terminal && split_) {
            const auto full     = law_.Space().Range();
            const bool lower    = step < 0.;
            const bool outward  = capStep_ && p.point_.x == (lower ? 0. : length_);
            const bool crossing = !lower && p.point_.x < length_;
            const bool interior = capStep_ && crossing && range_.y < full.y && Map(end) <= full.y;
            if (metric_ != 2. || !(outward || crossing) ||
                (!interior && (lower ? range_.x != full.x : range_.y != full.y))) {
                return {};
            }
            q = ClippedEnd(end, outward || interior);
        } else if (
            split_ && metric_ == 2. && (p.point_.x <= 0. || p.point_.x >= length_) &&
            (guess.x < 0. || guess.x > length_)) {
            const auto value = law_.Point(Map(p.point_.x));
            if (!value) {
                return {};
            }
            q = Contact(guess, p.tangent_, value->x + step * p.tangent_.y);
        } else {
            q = terminal ? Sample(end) : Solve(guess, p.tangent_);
        }
        /*
         * The retry plane is normal to the two support normals' cross product.
         * On split charts require both contacts to satisfy the adjusted
         * constraint before testing the candidate's forward direction.
         */
        if (!q && !terminal && split_ && metric_ == 2. && p.point_.x < length_ &&
            guess.x > length_ && range_.y == law_.Space().Range().y) {
            if (const auto contact = Adjusted(guess)) {
                q = Sample(contact->x);
                if (q) {
                    q->point_ = *contact;
                }
            }
        }
        if (!q && !terminal && !split_) {
            q = Sample(guess.x);
        }
        if (!q) {
            return {};
        }
        const auto lower = -.5 * width_, upper = 1.5 * width_;
        const auto transverse =
            terminal ? p.point_.y + (end - p.point_.x) * p.tangent_.y / p.tangent_.x : guess.y;
        if (!side && (transverse < lower || transverse > upper)) {
            const auto radius = std::clamp(transverse, lower, upper);
            const auto hit    = p.point_.x + (radius - p.point_.y) * p.tangent_.x / p.tangent_.y;
            q                 = Sample(hit);
            if (!q || std::abs(q->point_.y - radius) > kVariableApproximation) {
                return {};
            }
            q->point_.y = radius;
            terminal    = true;
        } else if (q->point_.y < lower || q->point_.y > upper) {
            return {};
        }
        auto delta     = q->point_ - p.point_;
        auto alignment = Dot(p.tangent_, q->tangent_);
        if (split_ && metric_ == 2. && q->point_.x > length_ &&
            (side || std::abs(Dot(q->tangent_, q->tangent_) - 1.) > 1.e-12)) {
            alignment = glm::dot(p.tangent_, q->tangent_) +
                        OtherTangent(p.tangent_) * OtherTangent(q->tangent_);
        }
        angle = std::acos(std::clamp(alignment, -1., 1.));
        if (angle > kAngle) {
            const auto magnitude = Scale(q->point_);
            // An accepted UV guess may still have a transverse residual.
            // ComputeNextPoint measures the center on the first offset
            // surface, using its rail ordinate and its offset separately.
            auto squared = Dot(delta, delta);
            if (upperTail && !terminal && q->contact_ != Pair{}) {
                const auto previous = p.contact_ == Pair{} ? p.point_.y : p.contact_.y;
                const auto radial   = q->contact_.y - previous;
                squared             = glm::dot(delta, delta) + radial * radial;
            }
            if (!split_ || (std::abs(step) > 1.e-9 && std::sqrt(squared) > 1.e-9 * magnitude)) {
                return {};
            }
        }

        // The forward test is in the first rail's UV chart.
        const auto projection = split_ ? adjustment_ : 1.;
        if (!(delta.x * step > 0.) || Dot(p.tangent_, delta, projection) * step < 0.) {
            return {};
        }
        if (terminal && !side) {
            step = std::copysign(
                std::sqrt(
                    Dot(delta, delta, adjustment_) / Dot(p.tangent_, p.tangent_, adjustment_)),
                step);
        }
        if (raw) {
            *raw = p.parameter_ + std::abs(step);
        }
        if (p.point_.x < length_ && q->point_.x >= length_) {
            const auto predicted = q->point_;
            q                    = Sample(length_);
            if (!q) {
                return {};
            }
            /*
             * An internal through point ends this support. The last cap
             * continues into a separately solved extension.
             */
            const bool internal = range_.y < law_.Space().Range().y;
            if (internal && capStep_ && split_ && metric_ == 2.) {
                const auto center    = [&](Pair point) { return frame_ * glm::dvec3(point, 1.); };
                const auto corrected = VariableThroughStep(
                    p.parameter_,
                    p.parameter_ + step,
                    center(p.point_),
                    center(predicted),
                    center(q->point_));
                if (!corrected) {
                    return {};
                }
                step = *corrected;
            } else {
                const auto snapped = q->point_ - p.point_;
                step *= std::sqrt(Dot(snapped, snapped)) / std::sqrt(Dot(delta, delta));
            }
            terminal = internal || q->point_.y == 0.;
        }

        // TestPoint stops on a normalized UV boundary before expanding this step.
        // The extended chart spans [-0.5, 1.5], so its tolerance scale is 1 + 1.5.
        if (split_ && !terminal && (q->point_.x < 0. || q->point_.x > length_)) {
            constexpr double kScale = 1. + 1.5;
            terminal                = std::abs(q->point_.x - end) <= length_ * kScale * 1.e-10 &&
                       std::abs(q->tangent_.x) > length_ * kScale * 1.e-5;
        }
        q->parameter_ = p.parameter_ + (cumulative_ ? std::abs(step) : step);
        return q;
    }

    /**
     * @brief Applies the angular step policy. Hermite UV and spatial rails coincide on a plane.
     * @param stations Traced prefix ending at the current point.
     * @param direction Positive or negative traversal sign.
     * @return True on reaching the extended boundary.
     */
    bool Advance(std::vector<Station>& stations, double direction) const {
        double step = direction * 100. * kVariableApproximation;
        while (stations.size() < kLimit) {
            if (WorkScope::Cancelled()) {
                return false;
            }
            const auto& p        = stations.back();
            bool        terminal = false;
            double      angle    = 0.;
            auto        q        = Trial(p, step, terminal, angle);
            if (!q) {
                do {
                    step /= kGrowth;
                    if (std::abs(step) < 1.e-10) {
                        const auto bound = direction < 0. ? -.5 * length_ : 1.5 * length_;
                        return split_ &&
                               std::abs(p.point_.x - bound) <= kDelta + 1.e-10 * Scale(p.point_);
                    }
                    q = Trial(p, step, terminal, angle);
                } while (!q);
            } else if (angle < kAngle / 4.) {
                auto trialStep = step;
                while (!terminal && q->point_.x != length_) {
                    bool clipped = false;
                    trialStep *= kGrowth;
                    double raw    = 0.;
                    auto   larger = Trial(p, trialStep, clipped, angle, &raw);
                    if (cumulative_) {
                        const auto candidate = larger ? std::optional{raw} : std::nullopt;
                        if (RetryVariableStep(q->parameter_, candidate, trialStep)) {
                            // Multiplying then dividing by 1.5 can change the last bit.
                            // Reuse the solved point only for an identical signed step.
                            if (trialStep == step) {
                                break;
                            }
                            step = trialStep;
                            q    = Trial(p, step, terminal, angle);
                            if (!q) {
                                return false;
                            }
                            break;
                        }
                    } else {
                        if (!larger) {
                            break;
                        }
                        // Legacy charts retain the last forward axial position.
                        if (direction > 0. && p.point_.x < length_ &&
                            larger->point_.x < q->point_.x) {
                            if (clipped) {
                                break;
                            }
                            continue;
                        }
                    }
                    q        = larger;
                    terminal = clipped;
                    step     = trialStep;
                }
            }
            if (split_ && !terminal && q->point_.x != length_) {
                const auto d         = q->point_ - p.point_;
                const auto magnitude = Scale(p.point_);
                if (std::sqrt(Dot(d, d)) < 1.e-10 * magnitude) {
                    return true;
                }
            }
            stations.push_back(*q);
            if (terminal) {
                return true;
            }
        }
        return false;
    }

public:

    /**
     * @brief Splits long spans in FlushCurve order, deferring both halves to the next pass.
     * @param stations Raw intersection samples in increasing trace parameter order.
     * @return Balanced samples, or an empty list when a midpoint cannot be constructed.
     */
    std::vector<Station> Balance(std::vector<Station> stations) const {
        if (stations.size() < 2 || stations.size() > kLimit) {
            return {};
        }
        const auto last = stations.size() - 1;
        if (last > 1) {
            const auto& tail     = stations[last - 1];
            const auto  previous = tail.parameter_ - stations[last - 2].parameter_;
            const auto  final    = stations[last].parameter_ - tail.parameter_;
            if (!(previous > 0. && final > 0.)) {
                return {};
            }
            if (previous / final > 10. && tail.point_.x != length_ && tail.point_.x != 0.) {
                stations[last - 1] = stations[last];
                stations.pop_back();
            }
        }

        const auto           cap = 3 * stations.size();
        std::vector<Station> next;
        while (stations.size() <= cap) {
            if (WorkScope::Cancelled()) {
                return {};
            }
            next.clear();
            double previous = 0.;
            for (std::size_t i = 1; i < stations.size(); ++i) {
                const auto& a    = stations[i - 1];
                const auto& b    = stations[i];
                const auto  span = b.parameter_ - a.parameter_;
                const auto  following =
                    i + 1 < stations.size() ? stations[i + 1].parameter_ - b.parameter_ : span;
                if (!(span > 0. && following > 0.)) {
                    return {};
                }
                if ((i == 1 || span / previous <= 2.8) && span / following <= 2.8) {
                    previous = span;
                    if (!next.empty()) {
                        next.push_back(b);
                    }
                    continue;
                }

                const auto             origin = .5 * (a.point_ + b.point_);
                const auto             normal = .5 * (a.tangent_ + b.tangent_);
                std::optional<Station> mid;
                // Keep the one-sided solver when either difference touches a chart boundary.
                const bool extended = (origin.x < 0. && origin.x > -.5 * length_ + kDelta) ||
                                      (origin.x > length_ && origin.x < 1.5 * length_ - kDelta);
                if (split_ && metric_ == 2. && extended) {
                    // FlushCurve normalizes the midpoint tangent before PointOnPlaneSolve.
                    const auto norm = std::sqrt(Dot(normal, normal));
                    if (norm > 0. && std::isfinite(norm)) {
                        mid = Contact(origin, normal / norm, origin.y, true);
                    }
                }
                if (!mid) {
                    mid = Solve(origin, normal, true);
                }
                /*
                 * PointOnPlaneSolve retries with the normal of the plane set to the
                 * cross product of both support normals. Both planar offsets have
                 * the same axial guess, so the adjusted constraint fixes z there.
                 */
                if (!mid) {
                    mid = Sample(origin.x, true);
                    if (!mid || std::abs(mid->point_.y - origin.y) > kVariableApproximation) {
                        return {};
                    }
                }
                mid->parameter_ = .5 * (a.parameter_ + b.parameter_);
                if (!(a.parameter_ < mid->parameter_ && mid->parameter_ < b.parameter_)) {
                    return {};
                }
                if (next.empty()) {
                    next.reserve(2 * stations.size());
                    next.insert(next.end(), stations.begin(), stations.begin() + i);
                }
                next.push_back(*mid);
                next.push_back(b);
                // The next comparison sees the newly inserted right half.
                previous = b.parameter_ - mid->parameter_;
            }
            if (next.empty()) {
                break;
            }
            stations.swap(next);
        }
        return stations;
    }

private:

    /**
     * @brief Law and physical scale of the two planar supports.
     */
    const Curve&      law_;
    double            length_, metric_, width_, adjustment_;
    bool              cumulative_, capStep_;
    const glm::dmat3& frame_;
    Pair              range_;
    bool              split_;
    unsigned          degree_;
};

}

std::optional<glm::dvec3>
VariableDifference(glm::dvec3 forward, glm::dvec3 backward, double step) noexcept {
    if (!(step > 0.) || !std::isfinite(step)) {
        return {};
    }
    auto       tangent = (forward - backward) / step;
    const auto squared = glm::dot(tangent, tangent);
    if (!(squared >= 1.e-24) || !std::isfinite(squared)) {
        return {};
    }
    if (std::abs(squared - 1.) > 1.e-24) {
        tangent /= std::sqrt(squared);
    }
    return tangent;
}

std::optional<double> VariableThroughStep(
    double     previous,
    double     trial,
    glm::dvec3 start,
    glm::dvec3 predicted,
    glm::dvec3 through) noexcept {
    /*
     * sm_UpdateTsectPoint subtracts accumulated parameters after the trial
     * has been stored. Evaluate both chords in world component order.
     */
    const auto distance = glm::distance(start, predicted);
    if (!(distance > 0.) || !std::isfinite(distance)) {
        return {};
    }
    const auto step = glm::distance(start, through) / distance * (trial - previous);
    if (!(step > 0.) || !std::isfinite(step)) {
        return {};
    }
    return step;
}

bool RetryVariableStep(double previous, std::optional<double> candidate, double& step) noexcept {
    if (candidate && *candidate > previous + 1.e-12) {
        return false;
    }
    step /= kGrowth;
    return true;
}

void ReverseVariableTrace(std::span<VariableStation> stations) noexcept {
    std::ranges::reverse(stations);
    double parameter = 0.;
    for (std::size_t i = 0; i < stations.size(); ++i) {
        // Subtract before overwriting the original abscissa. A single translation rounds
        // differently.
        const double delta =
            i + 1 < stations.size() ? stations[i].parameter_ - stations[i + 1].parameter_ : 0.;
        stations[i].parameter_ = parameter;
        parameter += delta;
    }
}

std::vector<VariableStation> RefineVariableTrace(
    const Curve&         law,
    double               length,
    double               metric,
    double               width,
    Pair                 range,
    std::vector<Station> stations) {
    if (!(length > 0. && width > 0. && std::isfinite(width) && metric > 1. && range.x < range.y) ||
        !std::isfinite(length) || !std::isfinite(metric)) {
        return {};
    }
    const auto full = law.Space().Range();
    if (!(full.x <= range.x && range.y <= full.y)) {
        return {};
    }
    double previous = -std::numeric_limits<double>::infinity();
    for (const auto& p : stations) {
        if (!(previous < p.parameter_) || !std::isfinite(p.parameter_) ||
            !std::isfinite(p.point_.x) || !std::isfinite(p.point_.y) ||
            !std::isfinite(p.opposite_) || !std::isfinite(p.tangent_.x) ||
            !std::isfinite(p.tangent_.y) || p.tangent_ == Pair(0.)) {
            return {};
        }
        previous = p.parameter_;
    }
    return March(law, length, metric, width, true, range, glm::dmat3(1.))
        .Balance(std::move(stations));
}

std::vector<VariableStation> VariableTrace(
    const Curve&        law,
    double              length,
    double              metric,
    double              width,
    bool                normalized,
    std::optional<Pair> edge,
    const glm::dmat3&   frame,
    bool                cumulative,
    bool                capStep) {
    const auto full  = law.Space().Range();
    const auto range = edge.value_or(full);
    if (!(full.x <= range.x && range.x < range.y && range.y <= full.y && length > 0. &&
          metric > 1. && width > 0.) ||
        !std::isfinite(length) || !std::isfinite(metric) || !std::isfinite(width)) {
        return {};
    }
    return March(law, length, metric, width, normalized, range, frame, cumulative, capStep).Run();
}

}
