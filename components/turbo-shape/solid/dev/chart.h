/**
 * @file chart.h
 * @brief Defines the neutral sheet of an analytic developable surface.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#ifndef TS_SOLID_DEV_CHART_H
#define TS_SOLID_DEV_CHART_H

#include "solid/surface/surface.h"

#include <glm/mat2x2.hpp>

namespace XOS::TS::Solid {

/**
 * @brief Reports the reason a neutral sheet or parameter curve could not be developed.
 */
enum class DevelopError {
    NONE,
    NOT_FINITE,
    FRAME,
    RADIUS,
    HALF_ANGLE,
    APEX,
    UNSUPPORTED,
    NOT_CERTIFIED
};

/**
 * @brief Maps analytic surface parameters to a plane at a signed normal offset.
 */
class SheetChart {
public:

    /**
     * @brief Constructs a length preserving chart for a plane or an analytic linear generator.
     * @param surface Native analytic surface, in its own parameterization.
     * @param depth Signed offset along the natural normal.
     * @param error Optional failure category.
     * @return Reusable chart, absent for unsupported surface parameters.
     */
    [[nodiscard]] static std::optional<SheetChart>
    From(const Surface& surface, double depth = 0., DevelopError* error = nullptr) noexcept;

    /**
     * @brief Constructs a chart for a possibly skew plane.
     * @param frame Origin and independent tangent vectors.
     * @param depth Signed normal offset.
     * @param error Optional failure category.
     * @return Chart or no value for a collapsed frame.
     */
    [[nodiscard]] static std::optional<SheetChart>
    Plane(const PlaneForm& frame, double depth = 0., DevelopError* error = nullptr) noexcept;

    /**
     * @brief Constructs a cylinder parameterized by azimuth and axial distance.
     * @param radius Reference radius.
     * @param depth Signed normal offset.
     * @param frame Origin and orthonormal radial axes.
     * @param error Optional failure category.
     * @return Chart with a positive neutral radius.
     */
    [[nodiscard]] static std::optional<SheetChart> Cylinder(
        double           radius,
        double           depth = 0.,
        const PlaneForm& frame = {},
        DevelopError*    error = nullptr) noexcept;

    /**
     * @brief Constructs a signed cone parameterized by azimuth and axial distance.
     * @param radius Radius at zero axial distance.
     * @param angle Signed half angle in radians.
     * @param depth Signed normal offset.
     * @param frame Origin and orthonormal radial axes.
     * @param error Optional failure category.
     * @return Chart or no value for an invalid angle or frame.
     */
    [[nodiscard]] static std::optional<SheetChart> Cone(
        double           radius,
        double           angle,
        double           depth = 0.,
        const PlaneForm& frame = {},
        DevelopError*    error = nullptr) noexcept;

    /**
     * @brief Develops one parameter point.
     * @param uv Native coordinates.
     * @param error Optional failure category.
     * @return Flat coordinates if on the supported side of the apex.
     */
    [[nodiscard]] std::optional<glm::dvec2> Point(glm::dvec2 uv, DevelopError* error = nullptr)
        const noexcept;

    /**
     * @brief Recovers parameters in the nearest developed turn.
     * @param flat Developed point.
     * @param nearU Reference longitude in radians.
     * @param error Optional failure category.
     * @return Native coordinates or no value at the cone apex.
     */
    [[nodiscard]] std::optional<glm::dvec2>
    Param(glm::dvec2 flat, double nearU = 0., DevelopError* error = nullptr) const noexcept;

    /**
     * @brief Computes the first partials of the development.
     * @param uv Native coordinates.
     * @param error Optional failure category.
     * @return Columns for the u and v derivatives.
     */
    [[nodiscard]] std::optional<glm::dmat2> Jacobian(glm::dvec2 uv, DevelopError* error = nullptr)
        const noexcept;

    /**
     * @brief Evaluates the neutral surface in world space.
     * @param uv Native coordinates.
     * @return World point or no value for invalid coordinates.
     */
    [[nodiscard]] std::optional<glm::dvec3> Lift(glm::dvec2 uv) const noexcept;

    /**
     * @brief Returns the change in radius per unit of axial distance.
     * @return Exact stored slope of the underlying linear generator.
     */
    [[nodiscard]] double Slope() const noexcept {
        return slope_;
    }

    /**
     * @brief Returns the signed half angle for interval development.
     * @return Zero for a linear map.
     */
    [[nodiscard]] double HalfAngle() const noexcept {
        return angle_;
    }

    /**
     * @brief Returns the radius at the frame origin.
     * @return Base radius or zero for a plane.
     */
    [[nodiscard]] double Radius() const noexcept {
        return radius_;
    }

    /**
     * @brief Returns the amount of offset from the original face.
     * @return Signed normal distance.
     */
    [[nodiscard]] double Depth() const noexcept {
        return depth_;
    }

private:

    /**
     * @brief Creates storage populated by the checked factories.
     */
    SheetChart() = default;

    /**
     * @brief Checks the radial domain at the requested height.
     * @param v Axial distance.
     * @return Nonnegative neutral radius or no value past an apex.
     */
    [[nodiscard]] std::optional<double> Radial(double v) const noexcept;

    PlaneForm  frame_;
    glm::dmat2 linear_{1.};
    glm::dvec3 normal_{};
    double     depth_ = 0., radius_ = 0., angle_ = 0., sine_ = 0., cosine_ = 1., slope_ = 0.;
};

}

#endif
