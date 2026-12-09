/**
 * @file decimal-units.h
 * @brief Declares locale-independent decimal conversion for numeric controls.
 */

#ifndef NXR_UI_VIEW_CONTROLLER_BASIC_DECIMAL_UNITS_H
#define NXR_UI_VIEW_CONTROLLER_BASIC_DECIMAL_UNITS_H

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

namespace XOS::UI::Detail {

/**
 * @brief Largest supported coefficient. The adjacent value represents overflow in parsing.
 */
inline constexpr std::int64_t kDecimalUnitLimit = 1000000000000000;

/**
 * @brief Largest supported fractional precision.
 */
inline constexpr unsigned kDecimalPrecisionLimit = 9;

/**
 * @brief Compute the number of units in one whole number.
 * @param decimals Fractional digit count at most kDecimalPrecisionLimit.
 * @return Positive power of ten.
 */
[[nodiscard]] std::int64_t GetDecimalScale(unsigned decimals) noexcept;

/**
 * @brief Parse a signed ASCII decimal and round a discarded half away from zero.
 * @param text Decimal with optional leading sign and decimal point.
 * @param decimals Fractional digit count at most kDecimalPrecisionLimit.
 * @return Coefficient, signed overflow sentinel, or no value on invalid syntax.
 */
[[nodiscard]] std::optional<std::int64_t> ParseDecimalUnits(
    std::string_view text,
    unsigned         decimals) noexcept;

/**
 * @brief Convert a finite floating-point value to the configured fixed precision.
 * @param number Programmatic value.
 * @param decimals Fractional digit count at most kDecimalPrecisionLimit.
 * @return Coefficient, or no value when the number cannot be represented.
 */
[[nodiscard]] std::optional<std::int64_t> ToDecimalUnits(double number, unsigned decimals) noexcept;

/**
 * @brief Format fixed decimal units without locale or intermediate floating-point arithmetic.
 * @param units Signed coefficient within the supported range.
 * @param decimals Fractional digit count at most kDecimalPrecisionLimit.
 * @return UTF-8 decimal text with exactly the specified precision.
 */
[[nodiscard]] std::string FormatDecimalUnits(std::int64_t units, unsigned decimals);

}

#endif
