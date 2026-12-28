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
#include "face-quadrature.h"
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
        if (std::abs(du) <= 1.e-12 || Detail::SameAbscissa(chart.minimum_v_, uv.y) ||
            Detail::SameAbscissa((uv.y - chart.minimum_v_) / 2., 1.e-12)) {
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
        const auto integral =
            Detail::IntegrateFaceSpan<4>(chart.minimum_v_, uv.y, 2., 1.e-8 / 10., floor, strip);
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
                if (const auto part =
                        Detail::IntegrateFaceSpan<4>(a, b, divisor, 1.e-8 / 10., floor, sample)) {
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
