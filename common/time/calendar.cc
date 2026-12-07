/**
 * @file calendar.cc
 * @brief Converts signed Unix timestamps and Gregorian calendar fields.
 */

#include "calendar.h"
#include "date.h"

#include <array>

namespace XOS::Common {
namespace {

/**
 * @brief Days preceding each month of a non-leap year, plus the end of December.
 */
constexpr std::array<std::int32_t, 13> kMonthStarts{
    0,
    31,
    59,
    90,
    120,
    151,
    181,
    212,
    243,
    273,
    304,
    334,
    365,
};

/**
 * @brief Number of years and days in a complete Gregorian leap cycle.
 */
constexpr std::int64_t kYearsPerCycle = 400;
constexpr std::int64_t kDaysPerCycle  = 146097;

/**
 * @brief Count civil days between the Unix epoch and the start of a full year.
 * @param year Gregorian year. May be negative.
 * @return Signed Unix day index at midnight on January 1.
 */
std::int64_t YearStart(std::int64_t year) noexcept {
    // Count leap days up to December 31 of the preceding year, including negative years.
    const auto     before               = year - 1;
    constexpr auto kLeapDaysBeforeEpoch = 1969 / 4 - 1969 / 100 + 1969 / 400;
    const auto     leapDays = Detail::FloorDivide(before, 4) - Detail::FloorDivide(before, 100) +
                          Detail::FloorDivide(before, 400);
    return 365 * (year - 1970) + leapDays - kLeapDaysBeforeEpoch;
}

/**
 * @brief Determine the day offset at the start of a normalized month.
 * @param year Gregorian year.
 * @param month Zero-based month index. Twelve refers to the next January.
 * @return Day index from the start of the year.
 */
std::int32_t MonthStart(std::int64_t year, std::size_t month) noexcept {
    return kMonthStarts[month] + (month >= 2 && Date::IsLeapYear(year));
}

}  // namespace

/**
 * @brief Determine the number of days from adjacent Gregorian month boundaries.
 * @param year Full Gregorian year.
 * @param month One-based calendar month.
 * @return Days in the month, or zero for an invalid month index.
 */
std::int32_t Date::DaysInMonth(std::int32_t year, std::int32_t month) noexcept {
    if (month < 1 || month > 12) {
        return 0;
    }
    return MonthStart(year, month) - MonthStart(year, month - 1);
}

namespace Detail {

/**
 * @brief Balance calendar and clock fields by Euclidean division before converting to milliseconds.
 * @param fields Input Gregorian year, month, day and time.
 * @return Normalized millisecond count, or an empty optional outside the working range.
 */
std::optional<std::int64_t> CalendarMilliseconds(const DateFields& fields) noexcept {
    // Widen input before balancing. Int32 fields can overflow the supported date range even
    // though all intermediate month, day and clock counts still fit in int64.
    const auto months = std::int64_t{fields.year_} * 12 + fields.month_ - 1;
    const auto year   = FloorDivide(months, 12);
    const auto month  = static_cast<std::size_t>(months - year * 12);
    const auto clock  = fields.hour_ * kMillisecondsPerHour +
                       fields.minute_ * kMillisecondsPerMinute +
                       fields.second_ * kMillisecondsPerSecond + fields.millisecond_;
    const auto     clockDays = FloorDivide(clock, kMillisecondsPerDay);
    const auto     day = YearStart(year) + MonthStart(year, month) + fields.day_ - 1 + clockDays;
    constexpr auto kWorkingDays = Date::max_unix_milliseconds_ / kMillisecondsPerDay + 1;
    if (day < -kWorkingDays || day > kWorkingDays) {
        return std::nullopt;
    }
    return day * kMillisecondsPerDay + (clock - clockDays * kMillisecondsPerDay);
}

/**
 * @brief Break a bounded millisecond count into civil date, weekday and clock fields.
 * @param milliseconds Calendar timestamp in the working range.
 * @return Normalized Gregorian fields.
 */
DateFields CalendarFields(std::int64_t milliseconds) noexcept {
    const auto day   = FloorDivide(milliseconds, kMillisecondsPerDay);
    const auto clock = milliseconds - day * kMillisecondsPerDay;

    // Estimate the year from the average cycle, then adjust for the leap days within that cycle.
    auto year = 1970 + FloorDivide(day * kYearsPerCycle, kDaysPerCycle);
    while (day < YearStart(year)) {
        --year;
    }
    while (day >= YearStart(year + 1)) {
        ++year;
    }
    const auto  dayOfYear = day - YearStart(year);
    std::size_t month     = 0;
    while (dayOfYear >= MonthStart(year, month + 1)) {
        ++month;
    }

    // The Unix epoch began on Thursday, four days after the Sunday weekday origin.
    const auto weekDay = (day + 4) - FloorDivide(day + 4, 7) * 7;
    return DateFields{
        .year_        = static_cast<std::int32_t>(year),
        .month_       = static_cast<std::int32_t>(month + 1),
        .day_         = static_cast<std::int32_t>(dayOfYear - MonthStart(year, month) + 1),
        .hour_        = static_cast<std::int32_t>(clock / kMillisecondsPerHour),
        .minute_      = static_cast<std::int32_t>((clock / kMillisecondsPerMinute) % 60),
        .second_      = static_cast<std::int32_t>((clock / kMillisecondsPerSecond) % 60),
        .millisecond_ = static_cast<std::int32_t>(clock % kMillisecondsPerSecond),
        .weekday_     = static_cast<std::int32_t>(weekDay),
    };
}

}  // namespace Detail
}  // namespace XOS::Common
