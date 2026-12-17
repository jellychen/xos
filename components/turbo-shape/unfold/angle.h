/**
 * @file angle.h
 * @brief Computes unsigned angles using the chord of the shorter arc.
 */

#ifndef TS_UNFOLD_ANGLE_H
#define TS_UNFOLD_ANGLE_H
#include <algorithm>
#include <cmath>
#include <numbers>

#include <Eigen/Core>

namespace XOS::TS::Detail {

/**
 * @brief Evaluates dot products in a fixed rounding order across Eigen vectorization modes.
 * @param u First vector.
 * @param v Second vector.
 * @return Scalar product for two or three coordinates.
 */
template <int N>
float ScalarProduct(const Eigen::Matrix<float, N, 1>& u, const Eigen::Matrix<float, N, 1>& v) {
    const float xy = std::fma(u.x(), v.x(), u.y() * v.y());
    if constexpr (N == 3) {
        return std::fma(u.z(), v.z(), xy);
    }

    return xy;
}

/**
 * @brief Uses the half-angle identity to avoid loss of precision near zero and pi.
 * @param u First incident direction.
 * @param v Second incident direction.
 * @return Angle between the directions in radians.
 */
template <int N>
float CornerAngle(Eigen::Matrix<float, N, 1> u, Eigen::Matrix<float, N, 1> v) {
    const float a = ScalarProduct(u, u), b = ScalarProduct(v, v);
    if (a > 1e-35f) {
        u *= 1.f / std::sqrt(a);
    } else {
        u.setZero();
    }
    if (b > 1e-35f) {
        v *= 1.f / std::sqrt(b);
    } else {
        v.setZero();
    }
    const bool obtuse = ScalarProduct(u, v) < 0;
    if (obtuse) {
        v = -v;
    }
    u -= v;
    const float angle = 2.f * std::asin(std::min(1.f, std::sqrt(ScalarProduct(u, u)) * .5f));
    return obtuse ? std::numbers::pi_v<float> - angle : angle;
}
}

#endif
