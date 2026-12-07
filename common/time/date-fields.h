/**
 * @file date-fields.h
 * @brief Defines date and clock fields in the proleptic Gregorian calendar.
 */

#ifndef COMMON_TIME_DATE_FIELDS_H
#define COMMON_TIME_DATE_FIELDS_H

#include <cstdint>

namespace XOS::Common {

/**
 * @brief One-based Gregorian calendar fields and a 24-hour clock.
 * @details Constructors that accept fields may balance values outside the canonical ranges.
 */
struct DateFields {
    /**
     * @brief Full year. Year zero is 1 BCE, and negative years precede it.
     */
    std::int32_t year_ = 1970;

    /**
     * @brief Calendar month. January is 1 and December is 12.
     */
    std::int32_t month_ = 1;

    /**
     * @brief Day of the month, starting at 1.
     */
    std::int32_t day_ = 1;

    /**
     * @brief Hour from 0 to 23.
     */
    std::int32_t hour_ = 0;

    /**
     * @brief Minute from 0 to 59.
     */
    std::int32_t minute_ = 0;

    /**
     * @brief Second from 0 to 59.
     */
    std::int32_t second_ = 0;

    /**
     * @brief Fractional second in whole milliseconds, from 0 to 999.
     */
    std::int32_t millisecond_ = 0;

    /**
     * @brief Day of the week from Sunday (0) to Saturday (6). Ignored on construction.
     */
    std::int32_t weekday_ = 4;

    /**
     * @brief Compare all calendar and clock fields.
     * @param other Fields to compare.
     * @return True when all fields, including the weekday, match.
     */
    [[nodiscard]] constexpr bool operator==(const DateFields& other) const noexcept = default;
};

}  // namespace XOS::Common

#endif  // COMMON_TIME_DATE_FIELDS_H
