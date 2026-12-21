/**
 * @file homogeneous.h
 * @brief Shares double-precision checks and rational differentiation constants.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#ifndef TS_SOLID_NURBS_HOMOGENEOUS_H
#define TS_SOLID_NURBS_HOMOGENEOUS_H

#include <algorithm>
#include <cmath>
#include <span>

#include <glm/glm.hpp>

namespace XOS::TS::Solid {

namespace Detail {
/**
 * @brief Tests the three Cartesian coordinates without testing any padding.
 * @param p Position or vector to inspect.
 * @return True when all coordinates are finite.
 */
[[nodiscard]] inline bool Finite(const glm::dvec3& p) noexcept {
    return std::isfinite(p.x) && std::isfinite(p.y) && std::isfinite(p.z);
}

/**
 * @brief Checks the stored homogeneous coordinates including the signed weight.
 * @param controls Complete control polygon or tensor net.
 * @return True for finite entries with at least one nonzero weight.
 */
[[nodiscard]] inline bool ValidControls(std::span<const glm::dvec4> controls) noexcept {
    bool weighted = false;
    for (const auto& h : controls) {
        if (!Finite(glm::dvec3(h)) || !std::isfinite(h.w)) {
            return false;
        }
        weighted |= h.w != 0.;
    }
    return weighted;
}

/**
 * @brief Tests whether division of a homogeneous value is numerically supported.
 * @param weight Evaluated homogeneous denominator.
 * @return True for a finite value separated from the pole threshold.
 */
[[nodiscard]] inline bool CanDivide(double weight) noexcept {
    return std::isfinite(weight) && std::abs(weight) > 1.e-300;
}

/**
 * @brief Binomial coefficients for the quotient rule through order four.
 */
inline constexpr unsigned kBinomial[5][5] = {
    {1},
    {1, 1},
    {1, 2, 1},
    {1, 3, 3, 1},
    {1, 4, 6, 4, 1}
};

/**
 * @brief Compares two homogeneous endpoints within a control net.
 * @param a First control.
 * @param b Second control.
 * @param extent World-space diagonal length of the net.
 * @return True for matching weights and positions at model-relative tolerance.
 */
[[nodiscard]] bool SameEnd(const glm::dvec4& a, const glm::dvec4& b, double extent) noexcept;

/**
 * @brief Measures the diagonal length of the Cartesian control box.
 * @param controls Curve or surface control points.
 * @return Zero for a point, infinite projection or an invalid box.
 */
[[nodiscard]] double Extent(std::span<const glm::dvec4> controls) noexcept;
}

}

#endif
