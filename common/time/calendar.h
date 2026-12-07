/**
 * @file calendar.h
 * @brief Shares internal Gregorian arithmetic between UTC and local conversions.
 */

#ifndef COMMON_TIME_CALENDAR_H
#define COMMON_TIME_CALENDAR_H

#include "date-fields.h"

#include <cstdint>
#include <optional>

namespace XOS::Common::Detail {

/**
 * @brief Milliseconds per second.
 */
inline constexpr std::int64_t kMillisecondsPerSecond = 1000;

/**
 * @brief Milliseconds per minute.
 */
inline constexpr std::int64_t kMillisecondsPerMinute = 60 * kMillisecondsPerSecond;

/**
 * @brief Milliseconds per hour.
 */
inline constexpr std::int64_t kMillisecondsPerHour = 60 * kMillisecondsPerMinute;

/**
 * @brief Milliseconds in a UTC day.
 */
inline constexpr std::int64_t kMillisecondsPerDay = 24 * kMillisecondsPerHour;

/**
 * @brief Divide toward negative infinity to balance fields before the epoch.
 * @param value Numerator.
 * @param divisor Positive denominator.
 * @return Quotient rounded down.
 */
[[nodiscard]] constexpr std::int64_t FloorDivide(
    std::int64_t value,
    std::int64_t divisor) noexcept {
    return value / divisor - (value % divisor < 0);
}

/**
 * @brief Balance a civil date into a calendar millisecond count.
 * @param fields Input date and clock fields. Weekday is ignored.
 * @return UTC interpretation of the fields, with one day of headroom for zone offsets,
 *         or an empty optional when the normalized value does not fit.
 */
[[nodiscard]] std::optional<std::int64_t> CalendarMilliseconds(const DateFields& fields) noexcept;

/**
 * @brief Convert a bounded calendar millisecond count to Gregorian fields.
 * @param milliseconds Calendar timestamp in the Date range with at most one day of headroom.
 * @return Normalized calendar and time fields.
 */
[[nodiscard]] DateFields CalendarFields(std::int64_t milliseconds) noexcept;

}  // namespace XOS::Common::Detail

#endif  // COMMON_TIME_CALENDAR_H
