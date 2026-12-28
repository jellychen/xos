/**
 * @file scalar-math.cc
 * @brief Evaluate scalar operations for constants, texture samples and path vertices.
 */

#include "scalar-math.h"

#include <glm/trigonometric.hpp>

#include <algorithm>
#include <cmath>
#include <limits>

namespace XOS::Nerion::Detail {

/**
 * @brief Blend a pair of distances inside the cubic smoothing region.
 * @param a First distance.
 * @param b Second distance.
 * @param width Positive smoothing width or zero for a hard boundary.
 * @return Smoothed lower distance.
 */
static float SmoothMin(float a, float b, float width) noexcept {
    const float overlap = width - std::abs(a - b);
    return overlap > 0 ? std::min(a, b) - overlap * (overlap / width) * (overlap / width) / 6
                       : std::min(a, b);
}

/**
 * @brief Evaluate one channel with defined boundary behavior for zero divisors.
 * @param op Arithmetic instruction selected by the compiler.
 * @param a First operand.
 * @param b Second operand or upper bound.
 * @param c Third operand, lower bound or smoothing width.
 * @return Arithmetic result before optional saturation.
 */
float EvaluateScalarMath(SvmOp op, float a, float b, float c) noexcept {
    switch (op) {
    case SvmOp::ADD:          return a + b;
    case SvmOp::SUBTRACT:     return a - b;
    case SvmOp::MULTIPLY:     return a * b;
    case SvmOp::DIVIDE:       return b == 0 ? 0 : a / b;
    case SvmOp::MULTIPLY_ADD: return a * b + c;
    case SvmOp::POWER:
        return b == 0 ? 1 : (a == 0 || (a < 0 && std::trunc(b) != b)) ? 0 : std::pow(a, b);
    case SvmOp::LOGARITHM:    return a > 0 && b > 0 && b != 1 ? std::log(a) / std::log(b) : 0;
    case SvmOp::SQRT:         return std::sqrt(std::max(0.f, a));
    case SvmOp::INVERSE_SQRT: return a > 0 ? 1 / std::sqrt(a) : 0;
    case SvmOp::ABSOLUTE:     return std::abs(a);
    case SvmOp::EXPONENT:     return std::exp(a);
    case SvmOp::MINIMUM:      return std::min(a, b);
    case SvmOp::MAXIMUM:      return std::max(a, b);
    case SvmOp::LESS_THAN:    return a < b;
    case SvmOp::GREATER_THAN: return a > b;
    case SvmOp::SIGN:         return float((a > 0) - (a < 0));
    case SvmOp::COMPARE:
        return a == b || std::abs(a - b) <= std::max(c, std::numeric_limits<float>::epsilon());
    case SvmOp::SMOOTH_MIN:     return SmoothMin(a, b, c);
    case SvmOp::SMOOTH_MAX:     return -SmoothMin(-a, -b, c);
    case SvmOp::ROUND:          return std::floor(a + 0.5f);
    case SvmOp::FLOOR:          return std::floor(a);
    case SvmOp::CEIL:           return std::ceil(a);
    case SvmOp::TRUNC:          return std::trunc(a);
    case SvmOp::FRACT:          return a - std::floor(a);
    case SvmOp::MODULO:         return b == 0 ? 0 : std::fmod(a, b);
    case SvmOp::FLOORED_MODULO: return b == 0 ? 0 : a - b * std::floor(a / b);
    case SvmOp::WRAP:           return b == c ? c : a - std::floor((a - c) / (b - c)) * (b - c);
    case SvmOp::SNAP:           return b == 0 ? 0 : std::floor(a / b) * b;
    case SvmOp::PINGPONG:       {
        if (b == 0.f) {
            return 0.f;
        }
        /*
         * Reduce to the fractional phase before reflecting around the midpoint.
         */
        const float phase = (a - b) / (2.f * b);
        return std::abs((phase - std::floor(phase)) * (2.f * b) - b);
    }
    case SvmOp::SINE:       return std::sin(a);
    case SvmOp::COSINE:     return std::cos(a);
    case SvmOp::TANGENT:    return std::tan(a);
    case SvmOp::ARCSINE:    return std::asin(std::clamp(a, -1.f, 1.f));
    case SvmOp::ARCCOSINE:  return std::acos(std::clamp(a, -1.f, 1.f));
    case SvmOp::ARCTANGENT: return std::atan(a);
    case SvmOp::ARCTAN2:    return a == 0 && b == 0 ? 0 : std::atan2(a, b);
    case SvmOp::SINH:       return std::sinh(a);
    case SvmOp::COSH:       return std::cosh(a);
    case SvmOp::TANH:       return std::tanh(a);
    case SvmOp::RADIANS:    return glm::radians(a);
    case SvmOp::DEGREES:    return glm::degrees(a);
    case SvmOp::GAMMA:      return b == 0.f ? 1.f : a > 0.f ? std::pow(a, b) : a;
    case SvmOp::HUE_SECTOR: {
        const float high = std::max({a, b, c});
        const float span = high - std::min({a, b, c});
        if (span == 0.f) {
            return 0.f;
        }
        return high == a ? (b - c) / span : high == b ? 2.f + (c - a) / span : 4.f + (a - b) / span;
    }
    case SvmOp::HSV_RED:   return std::clamp(std::abs(a - 3.f) - 1.f, 0.f, 1.f) * b + c;
    case SvmOp::HSV_GREEN: return std::clamp(2.f - std::abs(a - 2.f), 0.f, 1.f) * b + c;
    case SvmOp::HSV_BLUE:  return std::clamp(2.f - std::abs(a - 4.f), 0.f, 1.f) * b + c;
    default:               return 0.f;
    }
}

}
