/**
 * @file morph-fit.cc
 * @brief Certifies tensor and edge interpolation over every native parameter interval.
 * @details C++20 adaptation of solidcore-deform refit_surface and refit_curve. See solid/NOTICE.
 */

#include "morph-map.h"

#include "solid/nurbs/interpolate.h"
#include "solid/runtime/work-scope.h"

#include <algorithm>
#include <cmath>
#include <glm/geometric.hpp>

namespace XOS::TS::Solid::Detail {
namespace {
using Point                 = glm::dvec3;
using UV                    = glm::dvec2;
constexpr unsigned kSamples = 65;
constexpr unsigned kDepth   = 10;

/**
 * @brief Creates the clamped cubic knot averages in the original native interval.
 * @param range Parameter interval.
 * @param values Uniform samples for interpolation.
 * @return Cubic basis or no value for a degenerate interval.
 */
std::optional<Basis> Axis(UV range, std::span<double> values) {
    if (!(range.y - range.x > 1.e-12)) {
        return {};
    }
    const auto          n = values.size();
    std::vector<double> knots(n + 4, range.y);
    std::fill_n(knots.begin(), 4, range.x);
    for (std::size_t i = 0; i < n; ++i) {
        values[i] = i + 1 == n ? range.y : range.x + (range.y - range.x) * (double(i) / (n - 1));
        if (i >= 3 && i + 1 < n) {
            knots[i + 1] = (values[i - 2] + values[i - 1] + values[i]) / 3.;
        }
    }
    return Basis::Adopt(3, std::move(knots));
}

/**
 * @brief Bounds second partials by the derivative control hulls of a polynomial cubic fit.
 * @param controls U-fast fitted control net.
 * @param u Native U basis.
 * @param v Native V basis, absent for a curve.
 * @return UU, UV and VV upper norm bounds.
 */
Point Derivatives(std::span<const glm::dvec4> controls, const Basis& u, const Basis* v) {
    const auto n = u.Count(), m = v ? v->Count() : 1;
    const auto x  = u.Knots();
    const auto du = [&](std::size_t i, std::size_t k) {
        return Point(controls[k + 1] - controls[k]) * (3. / (x[i + 4] - x[i + 1]));
    };
    Point bound{};
    for (std::size_t j = 0; j < m; ++j) {
        for (std::size_t i = 0; i < n; ++i) {
            const auto k = i + n * j;
            if (i + 2 < n) {
                const auto d =
                    glm::length(du(i + 1, k + 1) - du(i, k)) * 2. / (x[i + 4] - x[i + 2]);
                bound.x = std::max(bound.x, d);
            }
            if (!v || j + 1 >= m) {
                continue;
            }
            const auto y = v->Knots();
            if (i + 1 < n) {
                const auto d = glm::length(du(i, k + n) - du(i, k)) * 3. / (y[j + 4] - y[j + 1]);
                bound.y      = std::max(bound.y, d);
            }
            if (j + 2 < m) {
                const auto first =
                    Point(controls[k + n] - controls[k]) * (3. / (y[j + 4] - y[j + 1]));
                const auto next =
                    Point(controls[k + 2 * n] - controls[k + n]) * (3. / (y[j + 5] - y[j + 2]));
                const auto d = glm::length(next - first) * 2. / (y[j + 4] - y[j + 2]);
                bound.z      = std::max(bound.z, d);
            }
        }
    }
    return bound;
}

/**
 * @brief Encloses the residual over a cell, recursing only where Taylor's bound is inconclusive.
 * @param map Mapped source geometry.
 * @param region Undeformed plane or line.
 * @param evaluate Fitted position and first partials.
 * @param second Sum of upper bounds for the two Hessians.
 * @param tolerance Test tolerance in world units.
 * @param lo Minimum parameter.
 * @param hi Maximum parameter.
 * @param budget Remaining cell inspections.
 * @param depth Number of previous splits.
 * @return True when every point stays within tolerance.
 */
bool Certify(
    const MorphMap&    map,
    const MorphRegion& region,
    const auto&        evaluate,
    Point              second,
    double             tolerance,
    UV                 lo,
    UV                 hi,
    unsigned&          budget,
    unsigned           depth = 0) {
    if (!budget || WorkScope::Cancelled()) {
        return false;
    }
    --budget;
    const auto mid = lo + .5 * (hi - lo);
    const auto fit = evaluate(mid), actual = map.Jet(region, mid);
    if (!fit || !actual) {
        return false;
    }
    const auto error = glm::distance(fit->point_, actual->point_);
    if (!(error <= tolerance)) {
        return false;
    }
    const auto   d = glm::max(mid - lo, hi - mid);
    const double linear =
        glm::distance(fit->du_, actual->du_) * d.x + glm::distance(fit->dv_, actual->dv_) * d.y;
    const auto remainder =
        .5 * (second.x * d.x * d.x + second.z * d.y * d.y) + second.y * d.x * d.y;
    const auto pad = 1.e-11 * (1. + glm::length(fit->point_) + glm::length(region.frame_.origin_));
    if (error + linear + remainder * (1. + 1.e-11) + pad <= tolerance) {
        return true;
    }
    if (depth >= kDepth || !(pad < tolerance)) {
        return false;
    }
    for (unsigned k = 0; k < (hi.y == lo.y ? 2u : 4u); ++k) {
        const UV a{k & 1 ? mid.x : lo.x, k & 2 ? mid.y : lo.y};
        const UV b{k & 1 ? hi.x : mid.x, k & 2 ? hi.y : mid.y};
        if (!Certify(map, region, evaluate, second, tolerance, a, b, budget, depth + 1)) {
            return false;
        }
    }
    return true;
}
}

/**
 * @brief Fits a mapped source surface, keeping the native U and V parameter ranges.
 * @param map Validated mapping.
 * @param source Rectangular source support.
 * @return Certified tensor surface or failure.
 */
Surface MorphPatch(const MorphMap& map, const MorphRegion& source) {
    const auto bound = map.Curvature(source);
    if (!bound) {
        return {};
    }
    const auto tol = .25 * map.options_.tolerance_;
    for (unsigned n = 5; n <= kSamples && !WorkScope::Cancelled(); n = 2 * n - 1) {
        std::vector<double> u(n), v(n);
        const auto          a = Axis({source.low_.x, source.high_.x}, u),
                   b          = Axis({source.low_.y, source.high_.y}, v);
        if (!a || !b) {
            return {};
        }
        std::vector<Point> data;
        data.reserve(n * n);
        for (auto t : v) {
            for (auto s : u) {
                auto p = map.Jet(source, {s, t});
                if (!p) {
                    return {};
                }
                data.push_back(p->point_);
            }
        }
        auto fit = InterpolateSurfaceAt(data, {*a, u}, {*b, v});
        if (!fit) {
            return {};
        }
        const auto second   = *bound + Derivatives(fit.ControlNet()->controls_, *a, &*b);
        const auto evaluate = [&](UV st) { return fit.Jet(st.x, st.y, 1); };
        unsigned   budget   = 65536;
        bool       pass     = true;
        for (unsigned j = 1; j < n && pass; ++j) {
            for (unsigned i = 1; i < n && pass; ++i) {
                pass = Certify(
                    map, source, evaluate, second, tol, {u[i - 1], v[j - 1]}, {u[i], v[j]}, budget);
            }
        }
        if (pass) {
            return fit;
        }
    }
    return {};
}

/**
 * @brief Refits a source line with the mapped vertices as endpoint constraints.
 * @param map Validated correspondence.
 * @param source Source segment in U.
 * @param start Original or mapped start point.
 * @param end Original or mapped end point.
 * @return Certified spatial curve or failure.
 */
std::optional<Curve>
MorphEdge(const MorphMap& map, const MorphRegion& source, Point start, Point end) {
    const auto bound = map.Curvature(source);
    if (!bound) {
        return {};
    }
    for (unsigned n = 9; n <= kSamples && !WorkScope::Cancelled(); n = 2 * n - 1) {
        std::vector<double> t(n);
        const auto          basis = Axis({source.low_.x, source.high_.x}, t);
        if (!basis) {
            return {};
        }
        std::vector<Point> points(n);
        points.front() = start;
        points.back()  = end;
        for (unsigned i = 1; i + 1 < n; ++i) {
            const auto p = map.Jet(source, {t[i], 0.});
            if (!p) {
                return {};
            }
            points[i] = p->point_;
        }
        auto curve = InterpolateCurveAt(points, {*basis, t});
        if (!curve) {
            return {};
        }
        const auto second   = *bound + Derivatives(curve->Controls(), *basis, nullptr);
        const auto evaluate = [&](UV uv) -> std::optional<SurfaceJet> {
            const auto jet = curve->Jet(uv.x, 1);
            if (!jet) {
                return {};
            }
            return SurfaceJet{(*jet)[0], (*jet)[1]};
        };
        unsigned budget = 4096;
        bool     pass   = true;
        for (unsigned i = 1; i < n && pass; ++i) {
            pass = Certify(
                map,
                source,
                evaluate,
                second,
                .25 * map.options_.tolerance_,
                {t[i - 1], 0.},
                {t[i], 0.},
                budget);
        }
        if (pass) {
            return curve;
        }
    }
    return {};
}

/**
 * @brief Verifies that no point of a common edge moves beyond tolerance.
 * @param map Surface correspondence.
 * @param source Original straight shared edge.
 * @return True on a bounded displacement.
 */
bool MorphFixed(const MorphMap& map, const MorphRegion& source) {
    const auto bound    = map.Curvature(source);
    const auto evaluate = [&](UV uv) -> std::optional<SurfaceJet> {
        const auto& f = source.frame_;
        return SurfaceJet{f.origin_ + uv.x * f.du_, f.du_};
    };
    unsigned budget = 4096;
    return bound && Certify(
                        map,
                        source,
                        evaluate,
                        *bound,
                        map.options_.tolerance_,
                        source.low_,
                        source.high_,
                        budget);
}

}
