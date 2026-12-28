/**
 * @file roll-chart.cc
 * @brief Maps a quadratic circular segment back to its analytic cylindrical support.
 * @details Adapted from NVIDIA USD BRep SmCone, SmPolarConversion and SmEllipse. See solid/NOTICE.
 */

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

#include "roll-chart.h"

#include "solid/nurbs/homogeneous.h"
#include "solid/affine/orthogonal.h"

#include <numbers>

namespace XOS::TS::Solid::Detail {

/**
 * @brief Rebuilds the trimmed line and sweep in SmCone and SmSurfOfRevolution order.
 * @details The STEP interval conversion and the second normalization are significant for
 * the axial flux of nearly vertical generators. Keep both even for nominally unit vectors.
 * @param low First generator parameter after shrinking the face.
 * @param high Final generator parameter after shrinking the face.
 * @param swap Keep the generator in U for the original intersection solve.
 * @return Rational support with the generator in V unless swapped.
 */
Surface RollChart::Trim(double low, double high, bool swap) const {
    if (!(0. <= low && low < high && high <= 1. && length_ > 0.)) {
        return {};
    }
    const auto   line      = length_ * axis_;
    const double magnitude = glm::length(line);
    if (!(magnitude > 0.)) {
        return {};
    }
    auto unit = line / magnitude;
    if (!Unitize(unit)) {
        return {};
    }
    const double         scale = magnitude / length_;
    const auto           start = cylinder_.origin_ + radius_ * cylinder_.du_;
    const auto           point = [&](double v) { return start + (v * length_ * scale) * unit; };
    std::optional<Curve> profile;
    if (low == 0. && high == 1.) {
        profile = Curve::Line(start, point(high));
    } else if (auto basis = Basis::Adopt(1, {low, low, high, high})) {
        profile = Curve::Adopt(
            std::move(*basis),
            {
                { point(low), 1.},
                {point(high), 1.}
        });
    }
    return profile ? Surface::RevolveNurbs(*profile, cylinder_.origin_, axis_, degrees_, swap)
                   : Surface{};
}

/**
 * @brief Checks compatibility with a bounded linear by quadratic cylindrical chart.
 * @param net Rational control net.
 * @return True when the required six controls and chart data are present.
 */
bool RollChart::Supports(const Tensor& net) const noexcept {
    const auto valid = [](const PlaneForm& frame) {
        return Finite(frame.origin_) && Finite(frame.du_) && Finite(frame.dv_) &&
               glm::length(glm::cross(frame.du_, frame.dv_)) > 1.e-12;
    };
    const glm::dvec2 unit{0., 1.};
    return net.controls_.size() == 6 && net.basis_[0].Degree() == 1 &&
           net.basis_[1].Degree() == 2 && net.basis_[0].Range() == unit &&
           net.basis_[1].Range() == unit && radius_ > 0. && length_ > 0. &&
           std::isfinite(radius_) && std::isfinite(length_) && degrees_ > 0. && degrees_ < 180. &&
           valid(cylinder_) && valid(polar_) && Finite(axis_) &&
           std::abs(glm::dot(axis_, axis_) - 1.) < 1.e-10;
}

/**
 * @brief Evaluates the analytic position with the polar coordinate of the original first row.
 * @param net Compatible cylindrical tensor.
 * @param uv Bounded generator and circular coordinates.
 * @return Cartesian position in model units.
 */
glm::dvec3 RollChart::Point(const Tensor& net, glm::dvec2 uv) const noexcept {
    const auto v = uv.y, t = 1. - v;
    double     angle = 0.;
    if (t <= 1.e-12) {
        angle = degrees_;
    } else if (v > 1.e-12) {
        const auto& p      = net.controls_;
        const auto  h      = (t * t) * p[0] + (t * v + v * t) * p[2] + (v * v) * p[4];
        const auto  radial = glm::dvec3(h) / h.w - polar_.origin_;
        auto radians       = std::atan2(glm::dot(radial, polar_.dv_), glm::dot(radial, polar_.du_));
        if (radians < 0.) {
            radians += 2. * std::numbers::pi;
        }
        angle = radians * (180. / std::numbers::pi);
        if (std::abs(angle - 360.) < 1.e-4) {
            angle = 0.;
        }
        angle = std::clamp(angle, 0., degrees_);
    }
    const auto theta = angle * std::numbers::pi / 180.;
    return cylinder_.origin_ +
           radius_ * (std::cos(theta) * cylinder_.du_ + std::sin(theta) * cylinder_.dv_) +
           (uv.x * length_) * axis_;
}

}
