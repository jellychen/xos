/**
 * @file face-centroid.cc
 * @brief Integrates oriented trims with nested Cash-Karp steps for area and first moments.
 * @details Adapted from USD BRep SmFace, SmIntegrator and SmApiQueries. See solid/NOTICE.
 */

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

#include "box-trim.h"
#include "contact-face.h"
#include "planar-chart.h"
#include "round-trim.h"

#include "solid/nurbs/homogeneous.h"

#include <algorithm>
#include <cmath>
#include <glm/geometric.hpp>

namespace XOS::TS::Solid {
namespace {

using Moments = glm::dvec4;

/**
 * @brief Tests SMLib's scaled limit on integration progress.
 * @param a First abscissa.
 * @param b Second abscissa.
 * @return True for indistinguishable coordinates.
 */
bool Same(double a, double b) noexcept {
    return std::abs(a - b) <= 1.e-12 * (1. + std::max(std::abs(a), std::abs(b)));
}

/**
 * @brief Advances all four components with a common adaptive step.
 * @param a First parameter.
 * @param b Last parameter.
 * @param divisor Initial step divisor.
 * @param floor Error scale minima for first moments and area.
 * @param sample Function of the parameter alone.
 * @return Integrated vector, absent when the step cannot advance.
 */
std::optional<Moments>
Integrate(double a, double b, double divisor, Moments floor, const auto& sample) {
    constexpr double c1 = 37. / 378., c3 = 250. / 621., c4 = 125. / 594., c6 = 512. / 1771.;
    constexpr double d1 = c1 - 2825. / 27648., d3 = c3 - 18575. / 48384., d4 = c4 - 13525. / 55296.,
                     d5 = -277. / 14336., d6 = c6 - .25;
    constexpr double accuracy = 1.e-8 / 10.;
    Moments          total{};
    double           x = a, h = (b - a) / divisor;
    if (Same(a, b) || Same(h, 1.e-12)) {
        return {};
    }
    for (unsigned i = 0; i < 10000; ++i) {
        const auto first = sample(x);
        if (!first) {
            return {};
        }
        const auto scale = glm::max(
            glm::max(floor, Moments(1.e-12)), glm::abs(total) + glm::abs(*first * h) + 1.e-24);
        if ((x + h - b) * (x + h - a) > 0.) {
            h = b - x;
        }
        double ratio;
        for (;;) {
            const auto second = sample(x + .2 * h), third = sample(x + .3 * h),
                       fourth = sample(x + .6 * h), fifth = sample(x + h),
                       sixth = sample(x + .875 * h);
            if (!second || !third || !fourth || !fifth || !sixth) {
                return {};
            }
            const auto error = glm::abs(
                (h * (d1 * *first + d3 * *third + d4 * *fourth + d5 * *fifth + d6 * *sixth)) /
                scale);
            ratio = std::max({error.x, error.y, error.z, error.w});
            if (!std::isfinite(ratio) || accuracy <= ratio * 1.e-12) {
                return {};
            }
            ratio /= accuracy;
            if (ratio <= 1.) {
                total += h * (c1 * *first + c3 * *third + c4 * *fourth + c6 * *sixth);
                break;
            }
            const double next = .9 * h * std::pow(ratio, -.25);
            h                 = h >= 0. ? std::max(next, .1 * h) : std::min(next, .1 * h);
            if (Same(x + h, x)) {
                return {};
            }
        }
        x += h;
        if ((x - b) * (b - a) >= 0.) {
            return total;
        }
        h = ratio > 1.89e-4 ? .9 * h * std::pow(ratio, -.2) : 5. * h;
        if (h == 0.) {
            return {};
        }
    }
    return {};
}

/**
 * @brief Integrates either exact UV splines or edges of the retained planar snapshot.
 * @param chart Plane, parameter scale and moment bounds.
 * @param trims Oriented source curves for a chart with explicit UV data.
 * @param native Native face supplied when only spatial trims are stored.
 * @param box Fixed-storage UV lines for a canonical box.
 * @return Area and centroid, absent on a failed inner or outer step.
 */
std::optional<std::pair<double, glm::dvec3>> Measure(
    const PlanarChart&         chart,
    std::span<const UVSpline>  trims,
    const Detail::ContactFace* native,
    const Detail::BoxTrim*     box = nullptr) {
    const auto&   frame    = chart.frame_;
    const auto    scale    = chart.scale_;
    const auto    center   = .5 * (chart.low_ + chart.high_);
    const auto    size     = chart.high_ - chart.low_;
    const double  side     = std::max({size.x, size.y, size.z});
    const double  estimate = side * side / 100.;
    const double  first    = estimate / 10. * std::sqrt(estimate);
    const Moments floor(first, first, first, estimate / 10.);
    const auto    jacobian = glm::length(glm::cross(frame.du_ * scale.x, frame.dv_ * scale.y));
    const auto    column   = [&](glm::dvec2 uv, double du) -> std::optional<Moments> {
        if (std::abs(du) <= 1.e-12 || Same(chart.minimum_v_, uv.y) ||
            Same((uv.y - chart.minimum_v_) / 2., 1.e-12)) {
            return Moments{};
        }
        /*
         * The analytic plane clamps evaluation coordinates, while the outer
         * integral retains the original spline parameter and derivative.
         */
        const double u     = box ? std::clamp(uv.x, 0., box->domain_.x) : uv.x;
        const auto   strip = [&](double v) -> std::optional<Moments> {
            if (box) {
                v = std::clamp(v, 0., box->domain_.y);
            }
            const auto p = frame.origin_ + u * frame.du_ * scale.x + v * frame.dv_ * scale.y;
            return Moments((p - center) * jacobian, jacobian);
        };
        const auto integral = Integrate(chart.minimum_v_, uv.y, 2., floor, strip);
        if (!integral) {
            return {};
        }
        return (*integral * du) * -1.;
    };
    const auto uses =
        native ? native->index_.body_.FaceEdges(native->face_) : std::span<const EdgeUse>{};
    Moments total{};
    for (std::size_t i = 0; i < uses.size() + trims.size() + (box ? box->ends_.size() : 0); ++i) {
        const auto* curve = native ? native->Spline(uses[i]) : nullptr;
        Moments     edge{};
        const auto  integrate = [&](double a, double b, const auto& sample) {
            for (const double divisor : {2., 8., 64., 512., 4096.}) {
                if (const auto part = Integrate(a, b, divisor, floor, sample)) {
                    edge += *part;
                    return true;
                }
            }
            return false;
        };
        if (box) {
            const auto& [a, b] = box->poles_[i];
            const double end   = box->ends_[i];
            if (a.x == b.x) {
                continue;
            }

            /*
             * SmLine retains its analytic [0,1] interval until the UV mirror
             * replaces it with a polynomial spline. Only U-varying lines contribute.
             */
            if (!box->mirrored_) {
                const double span = b.x - a.x;
                const auto   line = [&](double t) {
                    return column({a.x + (t / end) * span, a.y}, span * (1. / end));
                };
                if (!integrate(0., end, line)) {
                    return {};
                }
                total += edge;
                continue;
            }

            /*
             * Reduce the two degree-one basis rows in pole order. Keeping the
             * original knot interval preserves rounding in the derivative.
             */
            const auto sample = [&](double t) {
                const double right = end - t, width = right + t;
                const auto   p = (right / width) * a + (t / width) * b;
                return column(p, (-1. / width) * a.x + (1. / width) * b.x);
            };
            if (!integrate(0., end, sample)) {
                return {};
            }
        } else if (curve || !native) {
            const auto& space  = curve ? curve->Space() : trims[i].Space();
            const auto  limits = space.Range();
            double      start  = limits.x;
            for (double end : space.Knots()) {
                if (end <= start || end > limits.y) {
                    continue;
                }
                const auto sample = [&](double t) -> std::optional<Moments> {
                    /*
                     * SMLib NL_LEFT selects the span starting at the knot.
                     */
                    if (curve) {
                        const auto jet = curve->Jet(t, 1);
                        if (!jet) {
                            return {};
                        }
                        return column(native->UV((*jet)[0]), glm::dot((*jet)[1], frame.du_));
                    }
                    const auto jet = trims[i].Jet(t);
                    if (!jet) {
                        return {};
                    }
                    return column((*jet)[0], (*jet)[1].x);
                };
                if (!integrate(start, end, sample)) {
                    return {};
                }
                start = end;
            }
            if (native) {
                const auto& shell = native->index_.body_.Shell();
                if (&uses[i] != &shell.uses_[shell.edges_[uses[i].edge_].x]) {
                    edge = -edge;
                }
            }
        } else {
            const auto& shell = native->index_.body_.Shell();
            const auto& use   = uses[i];
            const auto  a     = native->UV(shell.vertices_[use.vertex_]);
            const auto  b     = native->UV(shell.vertices_[shell.uses_[use.next_].vertex_]);
            if (a.x == b.x) {
                continue;
            }
            const auto sample = [&](double t) { return column((1. - t) * a + t * b, b.x - a.x); };
            if (!integrate(0., 1., sample)) {
                return {};
            }
        }
        total += edge;
    }
    if (!(std::abs(total.w) >= 1.e-12 && std::isfinite(total.w))) {
        return {};
    }
    const auto centroid = center + glm::dvec3(total) / total.w;
    if (!Detail::Finite(centroid)) {
        return {};
    }
    return std::pair{std::abs(total.w), centroid};
}

}

/**
 * @brief Integrates source UV curves on their original plane.
 * @param trims Oriented boundary curves with positive homogeneous weights.
 * @return Positive area and centroid, absent on an invalid chart or failed evaluation.
 */
std::optional<std::pair<double, glm::dvec3>> PlanarChart::Properties(
    std::span<const UVSpline> trims) const {
    if (trims.empty() || !std::isfinite(minimum_v_) || !Detail::Finite(low_) ||
        !Detail::Finite(high_) || glm::any(glm::greaterThan(low_, high_)) ||
        !Detail::Finite(frame_.origin_) || !Detail::Finite(frame_.du_ * scale_.x) ||
        !Detail::Finite(frame_.dv_ * scale_.y) || !(scale_.x > 0. && scale_.y > 0.) ||
        glm::length(glm::cross(frame_.du_, frame_.dv_)) < 1.e-12) {
        return {};
    }
    return Measure(*this, trims, nullptr);
}

/**
 * @brief Integrates from minimum V to each oriented spatial edge projected onto the plane.
 * @return Positive area and centroid or no value on a failed span.
 */
std::optional<std::pair<double, glm::dvec3>> Detail::ContactFace::Properties() const {
    if (const auto box = BoxTrim::Read(*this)) {
        return Measure(box->chart_, {}, nullptr, &*box);
    }
    if (const auto cap = RoundTrim::Read(*this)) {
        return cap->chart_.Properties({&cap->curve_, 1});
    }
    const PlanarChart chart{
        frame_, {1., 1.},
         box_.low_, box_.high_, low_.y
    };
    return Measure(chart, {}, this);
}

/**
 * @brief Measures one bounded planar face on the retained snapshot.
 * @param face Snapshot face number.
 * @return Area and centroid, absent if no planar domain is available.
 */
std::optional<std::pair<double, glm::dvec3>> BodyQuery::PlanarFaceProperties(
    std::size_t face) const {
    if (!index_) {
        return {};
    }
    const auto prepared = Detail::ContactFace::Read(*this, *index_, face);
    return prepared ? prepared->Properties() : std::nullopt;
}

}
