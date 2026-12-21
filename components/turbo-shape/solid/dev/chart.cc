/**
 * @file chart.cc
 * @brief Develops plane, cylinder and cone parameters at a signed depth.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#include "chart.h"

#include "solid/nurbs/homogeneous.h"

#include <numbers>

namespace XOS::TS::Solid {
namespace {

using UV  = glm::dvec2;
using XYZ = glm::dvec3;

/**
 * @brief Returns failure without leaving a stale category in the caller.
 * @param error Optional diagnostic output.
 * @param why Failure category.
 * @return Empty optional marker.
 */
std::nullopt_t Refuse(DevelopError* error, DevelopError why) noexcept {
    if (error) {
        *error = why;
    }
    return std::nullopt;
}

/**
 * @brief Marks successful initialization or evaluation.
 * @param error Optional diagnostic output.
 */
void Clear(DevelopError* error) noexcept {
    if (error) {
        *error = DevelopError::NONE;
    }
}

/**
 * @brief Checks a parameter pair.
 * @param p Coordinates.
 * @return Whether both values are finite.
 */
bool Valid(UV p) noexcept {
    return std::isfinite(p.x) && std::isfinite(p.y);
}

/**
 * @brief Tests the frame of a surface of revolution.
 * @param frame Two radial axes at the origin.
 * @return Whether the frame preserves lengths.
 */
bool UnitFrame(const PlaneForm& frame) noexcept {
    return Detail::Finite(frame.origin_) && std::abs(glm::length(frame.du_) - 1.) <= 1.e-12 &&
           std::abs(glm::length(frame.dv_) - 1.) <= 1.e-12 &&
           std::abs(glm::dot(frame.du_, frame.dv_)) <= 1.e-12;
}

}

/**
 * @brief Reads native surface coordinates without assuming a rational patch has angular knots.
 * @param surface Analytic surface.
 * @param depth Normal distance.
 * @param error Optional diagnostic output.
 * @return Supported chart.
 */
std::optional<SheetChart>
SheetChart::From(const Surface& surface, double depth, DevelopError* error) noexcept {
    if (const auto* plane = std::get_if<PlaneForm>(surface.Form())) {
        return Plane(*plane, depth, error);
    }
    const auto* a = std::get_if<AxialForm>(surface.Form());
    if (!a || a->kind_ != AxialKind::LINEAR) {
        return Refuse(error, DevelopError::UNSUPPORTED);
    }
    const PlaneForm frame{a->origin_, a->x_, glm::cross(a->z_, a->x_)};
    if (a->radius_ == a->end_radius_) {
        return Cylinder(a->radius_, depth, frame, error);
    }
    const double slope = (a->end_radius_ - a->radius_) / a->height_;
    auto         chart = Cone(a->radius_, std::atan(slope), depth, frame, error);
    if (chart) {
        chart->slope_ = slope;
    }
    return chart;
}

/**
 * @brief Resolves the planar basis in an orthonormal frame.
 * @param frame Source origin and tangents.
 * @param depth Signed normal distance.
 * @param error Optional diagnostic output.
 * @return Chart retaining skew and scale.
 */
std::optional<SheetChart>
SheetChart::Plane(const PlaneForm& frame, double depth, DevelopError* error) noexcept {
    if (!std::isfinite(depth) || !Detail::Finite(frame.origin_) || !Detail::Finite(frame.du_) ||
        !Detail::Finite(frame.dv_)) {
        return Refuse(error, DevelopError::NOT_FINITE);
    }
    const auto   cross  = glm::cross(frame.du_, frame.dv_);
    const double length = glm::length(frame.du_), area = glm::length(cross);
    if (!(length > 0. && area > 0. && std::isfinite(area) && std::isfinite(length))) {
        return Refuse(error, DevelopError::FRAME);
    }
    SheetChart chart;
    chart.frame_  = frame;
    chart.depth_  = depth;
    chart.normal_ = cross / area;
    const auto x = frame.du_ / length, y = glm::cross(chart.normal_, x);
    chart.linear_ = {
        {length, 0.},
        {glm::dot(frame.dv_, x), glm::dot(frame.dv_, y)}
    };
    if (!Valid(chart.linear_[1]) || !(chart.linear_[1].y > 0.)) {
        return Refuse(error, DevelopError::FRAME);
    }
    Clear(error);
    return chart;
}

/**
 * @brief Checks both radii before building a cylindrical chart.
 * @param radius Original radius.
 * @param depth Normal distance.
 * @param frame Radial basis.
 * @param error Optional diagnostic output.
 * @return Valid cylinder chart.
 */
std::optional<SheetChart> SheetChart::Cylinder(
    double           radius,
    double           depth,
    const PlaneForm& frame,
    DevelopError*    error) noexcept {
    if (!UnitFrame(frame)) {
        return Refuse(error, DevelopError::FRAME);
    }
    if (!std::isfinite(radius) || !std::isfinite(depth) || !std::isfinite(radius + depth)) {
        return Refuse(error, DevelopError::NOT_FINITE);
    }
    if (!(radius > 0. && radius + depth > 0.)) {
        return Refuse(error, DevelopError::RADIUS);
    }
    SheetChart chart;
    chart.frame_       = frame;
    chart.normal_      = glm::cross(frame.du_, frame.dv_);
    chart.depth_       = depth;
    chart.radius_      = radius;
    chart.linear_[0].x = radius + depth;
    Clear(error);
    return chart;
}

/**
 * @brief Caches a cone's trigonometric factors.
 * @param radius Original radius at the origin.
 * @param angle Signed half angle.
 * @param depth Normal distance.
 * @param frame Radial basis.
 * @param error Optional diagnostic output.
 * @return Valid cone chart.
 */
std::optional<SheetChart> SheetChart::Cone(
    double           radius,
    double           angle,
    double           depth,
    const PlaneForm& frame,
    DevelopError*    error) noexcept {
    if (!UnitFrame(frame)) {
        return Refuse(error, DevelopError::FRAME);
    }
    if (!std::isfinite(radius) || !std::isfinite(depth) || !std::isfinite(angle)) {
        return Refuse(error, DevelopError::NOT_FINITE);
    }
    if (angle == 0. || std::abs(angle) >= .5 * std::numbers::pi) {
        return Refuse(error, DevelopError::HALF_ANGLE);
    }
    SheetChart chart;
    chart.frame_  = frame;
    chart.normal_ = glm::cross(frame.du_, frame.dv_);
    chart.depth_  = depth;
    chart.radius_ = radius;
    chart.angle_  = angle;
    chart.sine_   = std::sin(angle);
    chart.cosine_ = std::cos(angle);
    chart.slope_  = std::tan(angle);
    Clear(error);
    return chart;
}

/**
 * @brief Resolves both original and offset cone radii.
 * @param v Axial parameter.
 * @return Neutral radius when supported.
 */
std::optional<double> SheetChart::Radial(double v) const noexcept {
    const double r = radius_ + slope_ * v, neutral = r + depth_ * cosine_;
    if (r < 0. || neutral < 0. || !std::isfinite(neutral)) {
        return {};
    }
    return neutral;
}

/**
 * @brief Flattens the neutral sheet at a parameter point.
 * @param uv Native parameters.
 * @param error Optional diagnostic output.
 * @return Finite planar position.
 */
std::optional<glm::dvec2> SheetChart::Point(glm::dvec2 uv, DevelopError* error) const noexcept {
    if (!Valid(uv)) {
        return Refuse(error, DevelopError::NOT_FINITE);
    }
    UV p;
    if (angle_ == 0.) {
        p = linear_ * uv;
    } else {
        const auto radius = Radial(uv.y);
        if (!radius) {
            return Refuse(error, DevelopError::APEX);
        }
        const double phi = -uv.x * sine_;
        p                = (*radius / std::abs(sine_)) * UV(std::cos(phi), std::sin(phi));
    }
    if (!Valid(p)) {
        return Refuse(error, DevelopError::NOT_FINITE);
    }
    Clear(error);
    return p;
}

/**
 * @brief Inverts the planar metric or the unwrapped cone sector.
 * @param flat Developed point.
 * @param nearU Longitude selecting the nearest turn.
 * @param error Optional diagnostic output.
 * @return Finite native parameters.
 */
std::optional<glm::dvec2> SheetChart::Param(glm::dvec2 flat, double nearU, DevelopError* error)
    const noexcept {
    if (!Valid(flat) || !std::isfinite(nearU)) {
        return Refuse(error, DevelopError::NOT_FINITE);
    }
    UV uv;
    if (angle_ == 0.) {
        uv.y = flat.y / linear_[1].y;
        uv.x = (flat.x - uv.y * linear_[1].x) / linear_[0].x;
    } else {
        const double rho = std::hypot(flat.x, flat.y);
        const double r   = rho * std::abs(sine_) - depth_ * cosine_;
        if (rho == 0. || r < 0.) {
            return Refuse(error, DevelopError::APEX);
        }
        constexpr double kTurn = 2. * std::numbers::pi;
        const double     phi   = std::atan2(flat.y, flat.x);
        const double     turns = std::round((-nearU * sine_ - phi) / kTurn);
        uv                     = {-(phi + turns * kTurn) / sine_, (r - radius_) / slope_};
    }
    if (!Valid(uv)) {
        return Refuse(error, DevelopError::NOT_FINITE);
    }
    Clear(error);
    return uv;
}

/**
 * @brief Computes analytic derivatives in the developed frame.
 * @param uv Native parameters.
 * @param error Optional diagnostic output.
 * @return Derivative columns.
 */
std::optional<glm::dmat2> SheetChart::Jacobian(glm::dvec2 uv, DevelopError* error) const noexcept {
    if (!Valid(uv)) {
        return Refuse(error, DevelopError::NOT_FINITE);
    }
    Clear(error);
    if (angle_ == 0.) {
        return linear_;
    }
    const auto r = Radial(uv.y);
    if (!r) {
        return Refuse(error, DevelopError::APEX);
    }
    const double phi = -uv.x * sine_;
    const UV     radial(std::cos(phi), std::sin(phi));
    return glm::dmat2(
        UV(radial.y, -radial.x) * std::copysign(*r, sine_), radial * (slope_ / std::abs(sine_)));
}

/**
 * @brief Evaluates the offset surface in world coordinates.
 * @param uv Native parameters.
 * @return Finite position on the neutral sheet.
 */
std::optional<glm::dvec3> SheetChart::Lift(glm::dvec2 uv) const noexcept {
    if (!Valid(uv)) {
        return {};
    }
    XYZ p;
    if (angle_ == 0. && radius_ == 0.) {
        p = frame_.origin_ + uv.x * frame_.du_ + uv.y * frame_.dv_ + depth_ * normal_;
    } else {
        const auto r = Radial(uv.y);
        if (!r) {
            return {};
        }
        const auto radial = std::cos(uv.x) * frame_.du_ + std::sin(uv.x) * frame_.dv_;
        p                 = frame_.origin_ + (uv.y - depth_ * sine_) * normal_ + *r * radial;
    }
    if (!Detail::Finite(p)) {
        return {};
    }
    return p;
}

}
