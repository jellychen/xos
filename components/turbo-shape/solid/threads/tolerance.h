/**
 * @file tolerance.h
 * @brief Shares rounding and standard-specific calculations between class queries.
 * @details C++20 adaptation of SolidCore thread geometry. See solid/NOTICE.
 */

#ifndef TS_SOLID_THREADS_TOLERANCE_H
#define TS_SOLID_THREADS_TOLERANCE_H

#include "class-limits.h"

namespace XOS::TS::Solid::Threads::Detail {

/**
 * @brief Rounds a binary value to a nearest decimal grid, ties to even.
 * @param value Finite dimension.
 * @param scale Power of ten for the selected grid.
 * @return Rounded dimension.
 */
[[nodiscard]] double RoundEven(double value, double scale) noexcept;

/**
 * @brief Moves from the nearest R40 number by a given number of steps.
 * @param base Positive tolerance in micrometres.
 * @param shift Steps added to the base index.
 * @param printed Use ISO 965 two-digit substitutions below 100.
 * @param larger Choose the larger step at the geometric midpoint.
 * @return Preferred size or zero outside supported decades.
 */
[[nodiscard]] double Preferred(double base, int shift, bool printed, bool larger) noexcept;

/**
 * @brief Calculates metric size limits.
 * @param thread Resolved thread.
 * @param grade Class to calculate.
 * @return Native limits for a supported class.
 */
[[nodiscard]] std::optional<Limits> MetricLimits(const Specification& thread, Grade grade) noexcept;

/**
 * @brief Calculates unified size limits.
 * @param thread Resolved thread.
 * @param grade Class to calculate.
 * @return Native limits for a supported class.
 */
[[nodiscard]] std::optional<Limits> UnifiedLimits(
    const Specification& thread,
    Grade                grade) noexcept;

/**
 * @brief Calculates power thread size limits.
 * @param thread Resolved thread.
 * @param grade Class to calculate.
 * @return Native limits for a supported class.
 */
[[nodiscard]] std::optional<Limits> PowerLimits(const Specification& thread, Grade grade) noexcept;

/**
 * @brief Calculates trapezoidal thread size limits.
 * @param thread Resolved thread.
 * @param grade Class to calculate.
 * @return Native limits for a supported class.
 */
[[nodiscard]] std::optional<Limits> TrapezoidalLimits(
    const Specification& thread,
    Grade                grade) noexcept;

/**
 * @brief Calculates pipe thread size limits.
 * @param thread Resolved thread.
 * @param grade Class to calculate.
 * @return Native limits for a supported class.
 */
[[nodiscard]] std::optional<Limits> PipeLimits(const Specification& thread, Grade grade) noexcept;

/**
 * @brief Calculates whitworth thread size limits.
 * @param thread Resolved thread.
 * @param grade Class to calculate.
 * @return Native limits for a supported class.
 */
[[nodiscard]] std::optional<Limits> WhitworthLimits(
    const Specification& thread,
    Grade                grade) noexcept;

/**
 * @brief Calculates insert thread size limits.
 * @param thread Resolved thread.
 * @param grade Class to calculate.
 * @return Native limits for a supported class.
 */
[[nodiscard]] std::optional<Limits> InsertLimits(const Specification& thread, Grade grade) noexcept;

/**
 * @brief Divides signed fixed-point units with ties going to the even integer.
 * @param n Numerator.
 * @param den Positive divisor.
 * @return Rounded quotient.
 */
[[nodiscard]] std::int64_t Even(std::int64_t n, std::int64_t den) noexcept;

/**
 * @brief Tests for an inch buttress diameter and preferred pitch within the handbook.
 * @param diameter Nominal size in inches.
 * @param turns Threads per inch.
 * @return True when assigned the three handbook classes.
 */
[[nodiscard]] bool HandbookButtress(double diameter, double turns) noexcept;

}

#endif
