/**
 * @file linear-fit.h
 * @brief Retains the degree-one interpolation output before knot validation.
 * @details C++20 adaptation of NVIDIA USD BRep v1.0.1 SMLib. See solid/NOTICE.
 */

#ifndef TS_SOLID_NURBS_LINEAR_FIT_H
#define TS_SOLID_NURBS_LINEAR_FIT_H

#include <span>
#include <vector>

#include <glm/vec3.hpp>
#include <glm/vec4.hpp>

namespace XOS::TS::Solid {

/**
 * @brief Unchecked output of the linear branch of N_FitCrvInterp.
 */
struct LinearFit {
    /**
     * @brief Knot sequence, including any coincident endpoint parameters.
     */
    std::vector<double> knots_;

    /**
     * @brief Unit-weight poles in input order.
     */
    std::vector<glm::dvec4> controls_;
};

namespace Detail {
/**
 * @brief Copies the linear interpolation polygon before validating its spline space.
 * @param points At least two ordered finite samples.
 * @param parameters One computed unit-domain parameter per sample.
 * @return Raw knots and poles for validation or reference comparison.
 */
[[nodiscard]] LinearFit FitLinear(
    std::span<const glm::dvec3> points,
    std::span<const double>     parameters);
}

}

#endif
