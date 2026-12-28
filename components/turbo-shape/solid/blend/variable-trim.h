/**
 * @file variable-trim.h
 * @brief Analytic UV line with separate STEP and spline domains.
 * @details Adapted from SmLine and SmFilletSolver::CalcFilletGeom. See solid/NOTICE.
 */

#ifndef TS_SOLID_BLEND_VARIABLE_TRIM_H
#define TS_SOLID_BLEND_VARIABLE_TRIM_H

#include "variable-seed.h"

#include <algorithm>

namespace XOS::TS::Solid::Detail {

/**
 * @brief Open bounded line on one fillet support. Analytic speed may differ from spline speed.
 */
struct VariableTrim {
    glm::dvec2 origin_, axis_;
    double     scale_;
    glm::dvec2 analytic_, spline_;
    bool       reversed_;

    /**
     * @brief Drops a contact onto the bounded line, extending endpoint hits by the tangent.
     * @param uv Cleaned rail coordinates.
     * @return Clamped and extended parameters, absent on a singular or invalid chart.
     */
    [[nodiscard]] std::optional<VariableSeed> Project(glm::dvec2 uv) const noexcept {
#if defined(__clang__)
#pragma clang fp contract(off)
#endif
        const double width = spline_.y - spline_.x, length = analytic_.y - analytic_.x;
        const double square = glm::dot(axis_, axis_);
        if (!(width > 0. && length > 0. && square >= 1.e-24 && scale_ > 0.) ||
            !std::isfinite(width) || !std::isfinite(length) || !std::isfinite(scale_)) {
            return {};
        }
        const double step  = glm::dot(uv - origin_, axis_) / square / scale_;
        const double start = reversed_ ? spline_.y : spline_.x;
        const double span  = reversed_ ? -width : width;
        const double raw   = start + ((step - analytic_.x) / length * span);
        if (!std::isfinite(raw)) {
            return {};
        }
        const double drop = std::clamp(raw, spline_.x, spline_.y);
        double       t    = drop;
        if (std::abs(t - spline_.x) < 1.e-12 || std::abs(t - spline_.y) < 1.e-12) {
            const double coordinate =
                width <= 1.e-12 ? t : analytic_.x + ((t - start) / span * length);
            const auto   position = origin_ + coordinate * axis_ * scale_;
            const auto   tangent  = (reversed_ ? -axis_ : axis_) * scale_ * (length / width);
            const double squared  = glm::dot(tangent, tangent);
            if (squared >= 1.e-24) {
                t += glm::dot(uv - position, tangent) / squared;
            }
        }
        if (!std::isfinite(t)) {
            return {};
        }
        return VariableSeed{drop, t, spline_};
    }
};

}

#endif
