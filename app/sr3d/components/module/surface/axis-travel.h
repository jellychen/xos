#pragma once
#include <glm/glm.hpp>
#include <cmath>
#include <optional>

namespace XOS::Sr3d::Detail {
// For clip coordinates p + t*d, the pixel displacement along the projected
// line is t*velocity/(1 + t*depth). Invert it at the original grab point so
// an off-center knob press does not jump and perspective remains accurate.
struct AxisTravel {
    glm::dvec2 inverse_{};
    double depth_{};

    static std::optional<AxisTravel> Project(
        glm::dvec4 p, glm::dvec4 d, glm::dvec2 extent) {
        if (!(p.w > 0.)) return {};
        const double depth = d.w / p.w;
        const auto v = (glm::dvec2(d) - glm::dvec2(p) * depth) *
                       glm::dvec2(.5, -.5) * extent / p.w;
        const double square = glm::dot(v, v);
        if (!(square > 1.e-12 && std::isfinite(square))) return {};
        return AxisTravel{v / square, depth};
    }

    [[nodiscard]] double Distance(glm::dvec2 pixels) const {
        const double linear = glm::dot(pixels, inverse_);
        const double w = 1. - depth_ * linear;
        // Never wrap through the vanishing point onto the opposite ray.
        return w > 0. ? linear / w : std::copysign(2.e6, linear);
    }

    void Rebase(double distance) {
        const double w = 1. + depth_ * distance;
        if (!(w > 0.)) return;
        inverse_ *= w * w;
        depth_ /= w;
    }
};
}
