/**
 * @file scalar.h
 * @brief Floating-point primitives for contour normalization.
 */

#ifndef XOS_PICASSO_GEOMETRY_BOOLEAN_SCALAR_H
#define XOS_PICASSO_GEOMETRY_BOOLEAN_SCALAR_H

#include <algorithm>
#include <array>
#include <bit>
#include <cfloat>
#include <climits>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <limits>
#include <span>
#include <utility>

namespace XOS::Picasso::Detail::Boolean {

using Scalar = float;
/**
 * @brief Bounds for signed winding arithmetic, reserving the smallest value as unknown.
 */
inline constexpr int kMaxS32 = INT_MAX, kMinS32 = -INT_MAX, kNaN32 = INT_MIN;
/**
 * @brief Half a turn in radians for the trigonometric root solver.
 */
inline constexpr double kDoublePI = 3.14159265358979323846;
/**
 * @brief Single-precision range limit and nonfinite sentinels for geometric bounds.
 */
inline constexpr float kScalarMax = FLT_MAX, kScalarNaN = std::numeric_limits<float>::quiet_NaN(),
                       kScalarInfinity = std::numeric_limits<float>::infinity();
template <class T>
using Span = std::span<T>;

/**
 * @brief Round a working coordinate to the stored single precision.
 * @param v First scalar operand.
 * @return Nearest representable scalar at the active rounding mode.
 */
inline float DoubleToScalar(double v) {
    return static_cast<float>(v);
}

/**
 * @brief Map the sign and magnitude bits into signed order for ULP comparisons.
 * @param x Horizontal coordinate or scalar component.
 * @return Signed ordering key with both zero encodings mapped to zero.
 */
inline int OrderedFloatBits(float x) {
    int i = std::bit_cast<int>(x);
    return i < 0 ? -(i & INT_MAX) : i;
}

/**
 * @brief Remove the sign of a scalar.
 * @param v First scalar operand.
 * @return Nonnegative magnitude.
 */
inline float ScalarAbs(float v) {
    return std::abs(v);
}

/**
 * @brief Combine the magnitude of the first value with the sign of the second.
 * @param a First scalar operand.
 * @param b Second scalar operand.
 * @return Magnitude of the first operand with the sign of the second.
 */
inline float ScalarCopySign(float a, float b) {
    return std::copysign(a, b);
}

/**
 * @brief Round to the nearest integer with ties toward positive infinity.
 * @param x Horizontal coordinate or scalar component.
 * @return Rounded integer as a floating-point value.
 */
inline float ScalarRoundToScalar(float x) {
    return std::floor(double(x) + .5);
}

/**
 * @brief Preserve IEEE infinity and NaN semantics for a zero divisor.
 * @param x Horizontal coordinate or scalar component.
 * @param y Vertical coordinate or scalar component.
 * @return Quotient, including IEEE nonfinite results.
 */
inline double IeeeDivide(double x, double y) {
    return x / y;
}

/**
 * @brief Average two stored coordinates with double-precision intermediate range.
 * @param a First scalar operand.
 * @param b Second scalar operand.
 * @return Single-precision midpoint.
 */
inline float FloatMidpoint(float a, float b) {
    return (double(a) + b) * 0.5;
}

/**
 * @brief Compute the absolute magnitude without changing scalar precision.
 * @param x Horizontal coordinate or scalar component.
 * @return Nonnegative magnitude.
 */
template <class T>
auto TAbs(T x) {
    return std::abs(x);
}

/**
 * @brief Convert a flag or pointer to a truth value.
 * @param x Horizontal coordinate or scalar component.
 * @return True when the supplied value is nonzero.
 */
template <class T>
bool ToBool(T x) {
    return !!x;
}

/**
 * @brief Detect an unordered scalar.
 * @param x Horizontal coordinate or scalar component.
 * @return True when the is na n test succeeds.
 */
template <class T>
bool IsNaN(T x) {
    return std::isnan(x);
}

/**
 * @brief Reject infinite coordinates and unordered floating-point values.
 * @param p First scalar operand.
 * @param n Element count or control index.
 * @return True when all tested values are finite.
 */
template <class T, class N>
bool IsFinite(T* p, N n) {
    for (N i = 0; i < n; ++i) {
        if (!std::isfinite(p[i])) {
            return false;
        }
    }
    return true;
}

/**
 * @brief Reject infinite coordinates and unordered floating-point values.
 * @param x Horizontal coordinate or scalar component.
 * @return True when all tested values are finite.
 */
template <class... T>
bool IsFinite(T... x) {
    return (std::isfinite(x) && ...);
}

/**
 * @brief Restrict a scalar to a closed interval.
 * @param x Horizontal coordinate or scalar component.
 * @param a Second scalar operand.
 * @param b Third scalar operand.
 * @return Value bounded by the supplied endpoints.
 */
template <class T>
T TPin(T x, T a, T b) {
    return std::max(a, std::min(x, b));
}

/**
 * @brief Clear the requested number of bytes in caller storage.
 * @param p First scalar operand.
 * @param n Element count or control index.
 */
inline void ZeroBytes(void* p, size_t n) {
    std::memset(p, 0, n);
}

}

#endif
