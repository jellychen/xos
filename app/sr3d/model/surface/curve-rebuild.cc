/** Bounded refit and fixed-topology fitting of independent spatial curves. */
#include "exact.h"
#include "solid/curve/rebuild.h"
#include "solid/nurbs/banded.h"
#include <algorithm>

namespace XOS::Sr3d::Detail {
namespace {
using Curve = CAD::Curve;
using Point = glm::dvec3;

// Split only actual direction breaks. A full knot may still have a common tangent.
std::optional<CAD::CurveChange> Refit(const Curve& source, const CurveRebuild& fit) {
    const auto& basis = source.Space();
    if (!basis.IsClamped()) return {};
    const auto range = basis.Range();
    const auto knots = basis.Knots();
    std::vector<double> cuts{range.x};
    if (fit.corners_) {
        for (size_t i = basis.Degree() + 1; i < basis.Count();) {
            size_t j = i + 1;
            while (j < basis.Count() && knots[j] == knots[i]) ++j;
            if (j - i >= basis.Degree()) {
                auto sides = source.Sides(knots[i]);
                if (!sides) return {};
                const auto& [a, b] = *sides;
                if (!(glm::dot(a, b) > 0.) ||
                    glm::length(glm::cross(a, b)) > 1.e-8 * glm::length(a) * glm::length(b))
                    cuts.push_back(knots[i]);
            }
            i = j;
        }
    }
    if (cuts.size() == 1) return CAD::RebuildWithin(source, 3, fit.tolerance_, {}, {}, 512);
    if (cuts.size() > 512) return {};
    cuts.push_back(range.y);
    // Preserve the native relative duration of each piece when reassembling the fit.
    std::vector<glm::dvec4> poles;
    std::vector<double> joined(4, 0.);
    double bound = 0.;
    for (size_t i = 1; i < cuts.size(); ++i) {
        auto piece = source.Segment(cuts[i-1], cuts[i]);
        if (!piece) return {};
        auto result = CAD::RebuildWithin(*piece, 3, fit.tolerance_, {}, {}, 512);
        if (!result) return {};
        bound = std::max(bound, result->bound_);
        const auto cp = result->curve_.Controls();
        if (!poles.empty() && poles.back() != cp.front()) return {};
        poles.insert(poles.end(), cp.begin() + (i > 1), cp.end());
        if (poles.size() > 4096) return {};
        const auto k = result->curve_.Space().Knots();
        const double lo = (cuts[i-1] - range.x) / (range.y - range.x);
        const double hi = (cuts[i] - range.x) / (range.y - range.x);
        for (size_t j = 4; j < cp.size(); ++j) joined.push_back(std::lerp(lo, hi, k[j]));
        joined.insert(joined.end(), 3, hi);
    }
    joined.push_back(1.);
    auto space = CAD::Basis::Adopt(3, std::move(joined));
    if (!space) return {};
    auto curve = Curve::Adopt(std::move(*space), std::move(poles));
    if (!curve) return {};
    return CAD::CurveChange{std::move(*curve), bound};
}

// Least squares with pinned endpoints. A second-difference penalty controls the
// tradeoff between smooth control polygons and fidelity in explicit mode.
std::optional<Curve> FitControls(const Curve& source, const CurveRebuild& fit) {
    const bool fixed = fit.method_ == RebuildMethod::POINTS;
    const int degree = fixed ? std::min(3, fit.points_ - 1) : fit.degree_;
    const int n = fixed ? fit.points_ : degree + fit.spans_;
    auto space = CAD::Basis::Uniform(degree, n);
    if (!space) return {};
    auto range = source.Space().Range();
    auto first = source.Point(range.x), last = source.Point(range.y);
    if (!first || !last) return {};
    const bool closed = source.IsClosed() || glm::distance(*first, *last) < 1.e-10;
    if (closed && n < 4) return {};
    if (closed) last = first;
    if (n == 2) return Curve::LineChecked(*first, *last);
    const int band = std::max(2, degree), width = 2 * band + 1;
    std::vector<double> normal((n - 2) * width);
    std::array<std::vector<double>, 3> rhs;
    for (auto& values : rhs) values.resize(n - 2);
    const Point delta = *last - *first;
    auto row = [&](int base, std::span<const double> coeff, Point target, double scale) {
        if (base + int(coeff.size()) == n) target -= delta * coeff.back();
        for (int a = 0; a < int(coeff.size()); ++a) {
            const int i = base + a;
            if (i == 0 || i == n-1) continue;
            const double factor = coeff[a] * scale;
            for (int axis = 0; axis < 3; ++axis) rhs[axis][i-1] += factor * target[axis];
            for (int b = 0; b < int(coeff.size()); ++b) {
                const int j = base + b;
                if (j > 0 && j < n-1) normal[(i-1)*width + band + j-i] += factor * coeff[b];
            }
        }
    };
    const int samples = std::max(128, n * 8);
    for (int i = 1; i < samples; ++i) {
        double u = double(i) / samples;
        auto p = source.Point(std::lerp(range.x, range.y, u));
        auto values = space->Evaluate(u, 0);
        if (!p || !values) return {};
        row(int(values->first_), std::span(values->rows_[0]).first(degree + 1), *p - *first, 1.);
    }
    if (!fixed && fit.weight_ < 1.) {
        constexpr std::array second{1., -2., 1.};
        const double strength = double(samples) / n * .01 * (1. - fit.weight_) / (.01 + fit.weight_);
        for (int i = 0; i < n-2; ++i) row(i, second, Point(0.), strength);
    }
    auto factor = CAD::BandedFactor::Create(n - 2, band, normal, 1.e-14);
    if (!factor) return {};
    std::vector<glm::dvec4> poles(n, glm::dvec4(*first, 1.));
    poles.back() = glm::dvec4(*last, 1.);
    for (int axis = 0; axis < 3; ++axis) {
        auto values = factor->Solve(rhs[axis]);
        if (!values) return {};
        for (int i = 1; i < n-1; ++i) poles[i][axis] += (*values)[i-1];
    }
    if (closed && degree > 1) {
        auto a = source.Jet(range.x, 1), b = source.Jet(range.y, 1, true);
        if (a && b && glm::dot(glm::normalize((*a)[1]), glm::normalize((*b)[1])) > .999999) {
            if (n < 5) return {};
            auto tangent = (poles[1] - poles[n-2]) * .5;
            poles[1] = poles.front() + tangent;
            poles[n-2] = poles.back() - tangent;
        }
    }
    return Curve::Adopt(std::move(*space), std::move(poles));
}
}

const RebuildReport* RebuildPreview(const SurfaceModel& model) {
    return model.exact_ ? model.exact_->rebuild_report_.get() : nullptr;
}

bool ExactGeometry::RebuildCurves(const SurfaceOperation& op) {
    if (!op.rebuild_ || !op.rebuild_->Valid() || op.piece_ || op.amount_ != 0. ||
        op.ids_.empty() || op.ids_.size() > 128) return false;
    const auto& fit = *op.rebuild_;
    auto report = std::make_shared<RebuildReport>();
    std::vector<bool> seen(curves_.size());
    std::vector<Curve> results;
    for (auto id : op.ids_) {
        if (id >= curves_.size() || seen[id]) return false;
        seen[id] = true;
        const auto& source = curves_[id];
        if (fit.method_ == RebuildMethod::REFIT) {
            auto result = Refit(source, fit);
            if (!result) return false;
            report->deviation_ = std::max(report->deviation_, result->bound_);
            results.push_back(std::move(result->curve_));
        } else {
            auto result = FitControls(source, fit);
            if (!result) return false;
            const auto range = source.Space().Range();
            const int samples = std::max(256, 8 * int(result->Controls().size()));
            for (int i = 0; i <= samples; ++i) {
                const double u = double(i) / samples;
                auto p = source.Point(std::lerp(range.x, range.y, u)), q = result->Point(u);
                if (!p || !q) return false;
                report->deviation_ = std::max(report->deviation_, glm::distance(*p, *q));
            }
            results.push_back(std::move(*result));
        }
        auto& polygon = report->polygons_.emplace_back();
        for (auto h : results.back().Controls()) polygon.emplace_back(Point(h) / h.w - origin_);
        report->points_ += polygon.size();
    }
    for (size_t i = 0; i < results.size(); ++i) curves_[op.ids_[i]] = std::move(results[i]);
    rebuild_report_ = std::move(report);
    return true;
}
}
