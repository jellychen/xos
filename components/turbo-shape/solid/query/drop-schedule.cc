/**
 * @file drop-schedule.cc
 * @brief Applies curve-cache subdivision and stacked normal-line accuracy tests.
 * @details Adapted from SmCacheMgrCrv.cpp and SmSurfaceDropLib.cpp. See solid/NOTICE.
 */

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

#include "drop-schedule.h"

#include "drop-iso.h"
#include "drop-walk.h"
#include "solid/curve/curve-partition.h"
#include "solid/curve/closest.h"
#include "solid/curve/curve-values.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <glm/geometric.hpp>

namespace XOS::TS::Solid::Detail {
namespace {
using UV = glm::dvec2;

/**
 * @brief Measures a completed polynomial trim at the original uniform sample positions.
 * @param patch Support of the projected curve.
 * @param edge Spatial spline whose parameters increase with the trim.
 * @param trim Single continuous UV curve.
 * @param weighted Whether the spatial curve is rational.
 * @param peak Maximum absolute normal offset and lateral deviation from the march.
 * @return False when the regular surface or the bounded projection cannot be evaluated.
 */
bool SampleGap(
    TensorEvaluator& patch,
    const Curve&     edge,
    const Curve&     trim,
    bool             weighted,
    UV&              peak) {
    const auto     range = trim.Space().Range();
    const unsigned count = trim.Space().Degree() == 1 && edge.Space().Degree() == 1 &&
                                   trim.Space().Knots().size() == 4 &&
                                   edge.Space().Knots().size() == 4
                               ? 2
                               : 20;
    for (unsigned i = 0; i < count; ++i) {
        const auto t =
            i == count - 1 ? range.y : range.x + (double(i) / (count - 1)) * (range.y - range.x);
        const auto uv = CurvePoint<glm::dvec3>(trim.Space(), trim.Controls(), t, false, false);
        if (!uv) {
            return false;
        }
        const UV   p(*uv);
        glm::dvec3 point;
        const auto jet = patch.NonzeroTangents(p);
        if (!jet || !patch.Position(p, point)) {
            return false;
        }
        const auto normal = DropFrame::RegularNormal(*jet);
        if (!normal) {
            return false;
        }
        // A spline has no analytic line intersection in SmCurve. The supplied
        // guess selects the bounded local minimum on the spatial curve.
        const auto hit = LocalCurvePoint(edge, point, t, CurveExtremumMode::Minimum, range);
        if (!hit) {
            return false;
        }
        const auto q =
            CurvePoint<glm::dvec3>(edge.Space(), edge.Controls(), hit->parameter_, false, weighted);
        if (!q) {
            return false;
        }
        const auto offset    = glm::dot(*q - point, *normal);
        const auto deviation = glm::distance(*q, point + offset * *normal);
        if (!std::isfinite(offset) || !std::isfinite(deviation)) {
            return false;
        }
        peak.x = std::max(peak.x, std::abs(offset));
        peak.y = std::max(peak.y, deviation);
    }
    return true;
}

/**
 * @brief Measures a clipped leaf with the five chords of ApproximateLength.
 * @param edge Spatial spline.
 * @param range Parameter interval.
 * @return Polyline length or no value when a sample is undefined.
 */
std::optional<double> Chords(const Curve& edge, UV range) noexcept {
    auto last = edge.Point(range.x);
    if (!last) {
        return {};
    }
    double length = 0.;
    for (int i = 1; i <= 5; ++i) {
        const auto t = i == 5 ? range.y : range.x + (double(i) / 5.) * (range.y - range.x);
        const auto p = edge.Point(t);
        if (!p) {
            return {};
        }
        length += glm::distance(*last, *p);
        last = p;
    }
    return length;
}

}

/**
 * @brief Follows SmSurface::ApproxDerivativeLengths in U-major order.
 * @param support Full polynomial support, including any extension past a trim.
 * @param approximation Spatial accuracy requested by the edge use.
 * @return Native parameter tolerances or no value on invalid data.
 */
std::optional<UV> DropSchedule::Tolerance(const Surface& support, double approximation) {
    const auto* net = support.ControlNet();
    if (!net || !(approximation > 0. && std::isfinite(approximation))) {
        return {};
    }
    TensorEvaluator patch(*net, TensorEvaluator::Form::Polynomial);
    if (!patch.Polynomial()) {
        return {};
    }
    constexpr std::array samples{.15, .35, .65, .85};
    const auto           u = net->basis_[0].Range(), v = net->basis_[1].Range();
    UV                   sum(0.);
    for (double a : samples) {
        for (double b : samples) {
            const auto jet = patch.NonzeroTangents({u.x + a * (u.y - u.x), v.x + b * (v.y - v.x)});
            if (!jet) {
                return {};
            }
            sum.x += glm::length(jet->du_);
            sum.y += glm::length(jet->dv_);
        }
    }
    const UV tolerance = approximation / (sum / 16. + 1.);
    if (!(tolerance.x > 0. && tolerance.y > 0.)) {
        return {};
    }
    return tolerance;
}

/**
 * @brief Walks natural leaves in order, retaining solved right endpoints across bisections.
 * @param support Single polynomial chart.
 * @param edge Spatial spline.
 * @param interval Projection limits.
 * @param low Lower UV bound.
 * @param high Upper UV bound.
 * @param tolerance Boundary parameter tolerances.
 * @param approximation Spatial accuracy.
 * @param observations Optional storage for trial and test history.
 * @param peak Optional maximum normal and lateral distances after checking the trim.
 * @return Continuous linear or cubic UV curve when the whole interval is certified.
 */
std::optional<Curve> DropSchedule::Project(
    const Surface& support,
    const Curve&   edge,
    UV             interval,
    UV             low,
    UV             high,
    UV             tolerance,
    double         approximation,
    DropSchedule*  observations,
    UV*            peak) {
    if (observations) {
        observations->shortfall_ = false;
        observations->iso_.reset();
        observations->trials_.clear();
        observations->tests_.clear();
    }
    const auto* net   = support.ControlNet();
    const auto  range = edge.Space().Range();
    if (!net || !(range.x <= interval.x && interval.x < interval.y && interval.y <= range.y)) {
        return {};
    }
    TensorEvaluator patch(*net, TensorEvaluator::Form::Polynomial);
    DropWalk        walk(patch, edge, low, high, tolerance);
    if (!walk.BeginProjected(interval.x, approximation)) {
        return {};
    }
    if (auto iso = DropIso::Find(
            patch, edge, interval, walk.Current()->start_.point_, low, high, approximation)) {
        if (observations) {
            observations->iso_ = UV(iso->distance_, iso->deviation_);
        }
        if (peak) {
            *peak = {iso->distance_, iso->deviation_};
            if (!SampleGap(patch, edge, iso->line_, walk.weighted_, *peak)) {
                return {};
            }
        }
        return std::move(iso->line_);
    }
    UV         errors(0.);
    const auto measure = [&](const DropFrame& frame, bool split) {
        const auto target = CurvePoint<glm::dvec3>(
            edge.Space(), edge.Controls(), frame.start_.parameter_, false, walk.weighted_);
        if (!target) {
            return false;
        }
        const auto&  n = frame.normal_;
        const double d = glm::dot(*target - frame.point_, n) / glm::dot(n, n);
        errors.x       = std::max(errors.x, split ? d : std::abs(d));
        errors.y       = std::max(errors.y, glm::distance(*target, frame.point_ + d * n));
        return true;
    };
    if (peak && !measure(*walk.Current(), false)) {
        return {};
    }
    bool                  certified = true;
    std::vector<DropSpan> spans;
    const auto            count = edge.Space().Knots().size() - 1;
    spans.reserve(std::min<std::size_t>(count, 3332));
    const auto trial = [&](double end, bool split) {
        const auto start = walk.Current()->start_.parameter_;
        bool       accepted;
        const auto step = walk.Probe(end, approximation, support.Domain().period_, accepted);
        if (!step) {
            return false;
        }
        if (observations) {
            observations->trials_.emplace_back(UV(start, end), *step);
        }
        return accepted && (!peak || measure(*walk.Pending(), split));
    };
    const auto advance = [&](UV leaf) {
        if (leaf.y <= walk.Current()->start_.parameter_ || leaf.x >= interval.y) {
            return true;
        }
        if (leaf.x > walk.Current()->start_.parameter_) {
            leaf.x = walk.Current()->start_.parameter_;
        }
        if (leaf.x < interval.x - 1.e-12 || leaf.y > interval.y + 1.e-12) {
            leaf = {std::max(interval.x, leaf.x), std::min(interval.y, leaf.y)};
            if (leaf.x >= leaf.y) {
                return true;
            }
            const auto length = Chords(edge, leaf);
            if (!length) {
                return false;
            }
            if (*length < approximation) {
                return true;
            }
        }
        if (leaf.x != walk.Current()->start_.parameter_ || !trial(leaf.y, false)) {
            return false;
        }
        while (const auto* next = walk.Pending()) {
            DropSpan span{walk.Current()->start_, next->start_};
            DropFrame::Align(span.start_, span.end_, low, high, tolerance);
            const auto test = DropAccuracy::Test(support, edge, span, low, high, approximation);
            if (!test) {
                return false;
            }
            if (observations) {
                observations->tests_.emplace_back(span, *test);
            }
            const double a = span.start_.parameter_, b = span.end_.parameter_;
            // Follow the short-span override only to collect evidence. Never return its trim.
            if (!test->accepted_ && b - a < (interval.y - interval.x) / 8000.) {
                if (!observations) {
                    return false;
                }
                certified                = false;
                observations->shortfall_ = true;
            }
            if (test->accepted_ || b - a < (interval.y - interval.x) / 8000.) {
                if (spans.size() >= 3332 || !walk.Accept(b)) {
                    return false;
                }
                if (peak) {
                    errors.x = std::max(errors.x, test->distance_);
                    errors.y = std::max(errors.y, test->deviation_);
                }
                spans.push_back(span);
            } else {
                double end = b;
                for (unsigned attempt = 0;; ++attempt) {
                    const double mid = (a + end) / 2.;
                    if (!(a < mid && mid < end)) {
                        return false;
                    }
                    if (trial(mid, true)) {
                        break;
                    }
                    if (attempt == 5) {
                        return false;
                    }
                    end = mid;
                }
            }
        }
        return true;
    };
    bool       valid = true;
    const auto visit = [&](UV leaf, double, std::span<const glm::dvec4>) {
        if (valid) {
            valid = advance(leaf);
        }
    };
    if (!CurvePartition(15., visit).Build(edge, range, std::min(250., 30. * double(count))) ||
        !valid || !certified || walk.Current()->start_.parameter_ != interval.y) {
        return {};
    }
    auto trim = DropSpan::Join(spans, low, high, tolerance);
    if (peak && trim) {
        if (!SampleGap(patch, edge, *trim, walk.weighted_, errors)) {
            return {};
        }
        *peak = errors;
    }
    return trim;
}

}
