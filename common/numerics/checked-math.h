/**
 * @file checked-math.h
 * @brief Checks integral conversions and arithmetic before returning a result.
 */

#ifndef COMMON_NUMERICS_CHECKED_MATH_H
#define COMMON_NUMERICS_CHECKED_MATH_H

#include <concepts>
#include <limits>
#include <optional>
#include <type_traits>
#include <utility>

namespace XOS::Common {
namespace Detail {

/**
 * @brief Standard signed and unsigned integer types used for numeric conversions.
 * @tparam T Candidate integral type.
 */
template <class T>
concept Integer =
    std::same_as<T, signed char> || std::same_as<T, unsigned char> || std::same_as<T, short> ||
    std::same_as<T, unsigned short> || std::same_as<T, int> || std::same_as<T, unsigned int> ||
    std::same_as<T, long> || std::same_as<T, unsigned long> || std::same_as<T, long long> ||
    std::same_as<T, unsigned long long>;

}  // namespace Detail

/**
 * @brief Convert an integer only when the value is representable in the destination type.
 * @tparam To Destination integer type.
 * @tparam From Source integer type.
 * @param value Source value.
 * @return Converted value or an empty optional on range failure.
 */
template <Detail::Integer To, Detail::Integer From>
[[nodiscard]] constexpr std::optional<To> CheckedCast(From value) noexcept {
    if (!std::in_range<To>(value)) {
        return std::nullopt;
    }
    return static_cast<To>(value);
}

/**
 * @brief Add two integers with range checking.
 * @tparam T Integer type of both operands and the result.
 * @param left First addend.
 * @param right Second addend.
 * @return Sum or an empty optional on overflow or underflow.
 */
template <Detail::Integer T>
[[nodiscard]] constexpr std::optional<T> CheckedAdd(T left, T right) noexcept {
    // Subtract from the bound on the same side of zero as the second operand.
    if ((right > 0 && left > std::numeric_limits<T>::max() - right) ||
        (right < 0 && left < std::numeric_limits<T>::min() - right)) {
        return std::nullopt;
    }
    return static_cast<T>(left + right);
}

/**
 * @brief Subtract two integers with range checking.
 * @tparam T Integer type of both operands and the result.
 * @param left Minuend.
 * @param right Subtrahend.
 * @return Difference or an empty optional on overflow or underflow.
 */
template <Detail::Integer T>
[[nodiscard]] constexpr std::optional<T> CheckedSubtract(T left, T right) noexcept {
    // Shift the bound by right to avoid negating the minimum signed value.
    if ((right > 0 && left < std::numeric_limits<T>::min() + right) ||
        (right < 0 && left > std::numeric_limits<T>::max() + right)) {
        return std::nullopt;
    }
    return static_cast<T>(left - right);
}

/**
 * @brief Multiply two integers with range checking.
 * @tparam T Integer type of both operands and the result.
 * @param left First factor.
 * @param right Second factor.
 * @return Product or an empty optional on overflow or underflow.
 */
template <Detail::Integer T>
[[nodiscard]] constexpr std::optional<T> CheckedMultiply(T left, T right) noexcept {
    // Zero produces an exact result and must never become a divisor.
    if (left == 0 || right == 0) {
        return T{0};
    }

    // Choose the result bound from the operand signs and keep minimum divided by -1 out
    // of the bound calculation.
    constexpr auto kMax = std::numeric_limits<T>::max();
    if constexpr (std::is_signed_v<T>) {
        constexpr auto kMin         = std::numeric_limits<T>::min();
        const bool     outsideRange = left > 0
                                          ? (right > 0 ? left > kMax / right : right < kMin / left)
                                          : (right > 0 ? left < kMin / right : left < kMax / right);
        if (outsideRange) {
            return std::nullopt;
        }
    } else if (left > kMax / right) {
        return std::nullopt;
    }
    return static_cast<T>(left * right);
}

}  // namespace XOS::Common

#endif  // COMMON_NUMERICS_CHECKED_MATH_H
