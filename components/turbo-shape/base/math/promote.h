/**
 * @file promote.h
 * @brief Selects a component type for mixed grid arithmetic, including vector operands.
 */

#ifndef TS_BASE_MATH_PROMOTE_H
#define TS_BASE_MATH_PROMOTE_H

#include <limits>
#include <type_traits>

namespace XOS::TS::Math {

/**
 * @brief Tests whether the second operand requires a wider numeric representation.
 * @return True for a wider source range or a user type combined with a scalar target.
 */
template <class Target, class Source>
constexpr bool NeedsWiderRange() noexcept {
    if constexpr (!std::is_arithmetic_v<Target> || !std::is_arithmetic_v<Source>) {
        return std::is_arithmetic_v<Target>;
    } else if constexpr (std::is_integral_v<Target> != std::is_integral_v<Source>) {
        return std::is_floating_point_v<Source>;
    } else if constexpr (std::is_unsigned_v<Target> && std::is_signed_v<Source>) {
        return true;
    } else {
        using Left  = std::numeric_limits<Target>;
        using Right = std::numeric_limits<Source>;
        return Left::max_exponent < Right::max_exponent ||
               (Left::max_exponent == Right::max_exponent && Left::digits < Right::digits);
    }
}

/**
 * @brief Retains user-defined types during vector and scalar overload resolution.
 */
template <class Left, class Right>
using Promoted = std::conditional_t<NeedsWiderRange<Left, Right>(), Right, Left>;

}

#endif
