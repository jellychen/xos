/**
 * @file variable-support.h
 * @brief Evaluates planar rolling-sphere supports in their original or extended chart.
 * @details Adapted from SmPlane, SmOffsetSurface and SmVariableRadiusFS. See solid/NOTICE.
 */

#ifndef TS_SOLID_BLEND_VARIABLE_SUPPORT_H
#define TS_SOLID_BLEND_VARIABLE_SUPPORT_H

#include "variable-system.h"

#include <array>
#include <cmath>
#include <optional>
#include <glm/geometric.hpp>

namespace XOS::TS::Solid::Detail {

/**
 * @brief A planar support and its optional nonrational bilinear extension.
 */
struct PlanarSupport {
    /* Unscaled frame and original parameter bounds. */
    glm::dvec3 origin_, x_, y_;
    glm::dvec2 scale_, low_, high_;

    /* Extension bounds and poles, with V advancing first. */
    glm::dvec2                extendedLow_{}, extendedHigh_{};
    std::array<glm::dvec3, 4> poles_{};

    /**
     * @brief Evaluates the signed offset and its oriented radius derivative.
     * @param q Trial UV inside the original or already extended domain.
     * @param radius Mapped radius law value.
     * @param orientation Support sign, positive or negative one.
     * @return Regular offset jet or no value outside the supported charts.
     */
    [[nodiscard]] std::optional<VariableSupport>
    Evaluate(glm::dvec2 q, double radius, double orientation) const noexcept {
#if defined(__clang__)
#pragma clang fp contract(off)
#endif
        if (std::abs(orientation) != 1. || !std::isfinite(radius)) {
            return {};
        }
        VariableSupport result{};
        auto& [point, du, dv, normal] = result;
        glm::dvec3 mixed{};
        if (q.x >= low_.x && q.x <= high_.x && q.y >= low_.y && q.y <= high_.y) {
            point = origin_ + q.x * x_ * scale_.x + q.y * y_ * scale_.y;
            du    = x_ * scale_.x;
            dv    = y_ * scale_.y;
        } else {
            const auto left = q - extendedLow_, right = extendedHigh_ - q;
            if (!(left.x >= 0. && left.y >= 0. && right.x >= 0. && right.y >= 0. &&
                  extendedHigh_.x > extendedLow_.x && extendedHigh_.y > extendedLow_.y)) {
                return {};
            }
            const auto inverse = 1. / (left + right);
            for (unsigned i = 0; i < 2; ++i) {
                const double u = (i ? left.x : right.x) * inverse.x;
                const double a = i ? inverse.x : -inverse.x;
                for (unsigned j = 0; j < 2; ++j) {
                    const double v = (j ? left.y : right.y) * inverse.y;
                    const double b = j ? inverse.y : -inverse.y;
                    const auto   p = poles_[2 * i + j];
                    point += (u * v) * p;
                    du += (a * v) * p;
                    dv += (u * b) * p;
                    mixed += (a * b) * p;
                }
            }
        }

        const auto cross  = glm::cross(du, dv);
        const auto length = glm::length(cross);
        if (!(length > 0.) || !std::isfinite(length)) {
            return {};
        }
        const auto   n          = cross / length;
        const double offset     = radius * orientation;
        const auto   derivative = [&](glm::dvec3 d) { return (d - glm::dot(n, d) * n) / length; };
        point += offset * n;
        du += offset * derivative(glm::cross(du, mixed));
        dv += offset * derivative(glm::cross(mixed, dv));

        /* LoadJacobian unitizes the offset tangents' cross product again. */
        normal               = glm::cross(du, dv);
        const double squared = glm::dot(normal, normal);
        if (!(squared >= 1.e-24) || !std::isfinite(squared) ||
            !(glm::dot(du, du) >= 1.e-24 && glm::dot(dv, dv) >= 1.e-24) ||
            !std::isfinite(point.x) || !std::isfinite(point.y) || !std::isfinite(point.z)) {
            return {};
        }
        if (std::abs(squared - 1.) > 1.e-24) {
            normal /= std::sqrt(squared);
        }
        normal *= orientation;
        return result;
    }
};

}

#endif
