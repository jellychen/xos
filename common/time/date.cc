/**
 * @file date.cc
 * @brief Implements fixed-offset calendars, ISO formatting and date arithmetic.
 */

#include "date.h"
#include "calendar.h"
#include "../numerics/checked-math.h"

#include <algorithm>
#include <array>
#include <cstdio>

namespace XOS::Common {
namespace {

/**
 * @brief Largest minute count in a signed ISO hour and minute offset.
 */
constexpr std::int64_t kMaxOffsetMinutes = 23 * 60 + 59;

/**
 * @brief Validate a fixed offset provided by a caller.
 * @param offset Offset east of UTC.
 * @return True when it fits in signed ISO hours and minutes.
 */
bool IsValidOffset(std::chrono::minutes offset) noexcept {
    return offset.count() >= -kMaxOffsetMinutes && offset.count() <= kMaxOffsetMinutes;
}

/**
 * @brief Serialize normalized fields and an already validated offset.
 * @param fields Full date and time at the supplied offset.
 * @param offset Offset east of UTC in minutes.
 * @return Owned ECMAScript-style ISO date-time string.
 * @throws std::bad_alloc If formatting cannot allocate result storage.
 */
std::string FormatIso(const DateFields& fields, std::chrono::minutes offset) {
    // The longest ISO result has seven year bytes, 19 date/time bytes and six offset bytes.
    std::array<char, 40> output;
    const auto           yearFormat = fields.year_ >= 0 && fields.year_ <= 9999 ? "%04d" : "%+07d";
    const auto           yearLength =
        std::snprintf(output.data(), output.size(), yearFormat, static_cast<int>(fields.year_));
    const auto tailLength = std::snprintf(
        output.data() + yearLength,
        output.size() - yearLength,
        "-%02d-%02dT%02d:%02d:%02d.%03d",
        static_cast<int>(fields.month_),
        static_cast<int>(fields.day_),
        static_cast<int>(fields.hour_),
        static_cast<int>(fields.minute_),
        static_cast<int>(fields.second_),
        static_cast<int>(fields.millisecond_));
    const auto length = yearLength + tailLength;
    if (offset == std::chrono::minutes::zero()) {
        output[length] = 'Z';
        return std::string(output.data(), length + 1);
    }

    // Offsets are validated before formatting, so the magnitude always fits in HH:MM.
    const int minutes   = static_cast<int>(offset.count());
    const int magnitude = minutes < 0 ? -minutes : minutes;
    std::snprintf(
        output.data() + length,
        output.size() - length,
        "%c%02d:%02d",
        minutes < 0 ? '-' : '+',
        magnitude / 60,
        magnitude % 60);
    return std::string(output.data(), length + 6);
}

}  // namespace

/**
 * @brief Snapshot the wall clock and constrain it to the supported Date range.
 * @return Millisecond date representing the wall clock.
 */
Date Date::Now() noexcept {
    return Date(std::clamp(
        GetUnixTimestampMilliseconds(), -max_unix_milliseconds_, max_unix_milliseconds_));
}

/**
 * @brief Convert whole Unix seconds without overflowing the intermediate multiplication.
 * @param seconds Seconds from the Unix epoch.
 * @return Date within the supported range, or no value.
 */
std::optional<Date> Date::FromUnixSeconds(std::int64_t seconds) noexcept {
    const auto milliseconds = CheckedMultiply(seconds, Detail::kMillisecondsPerSecond);
    return milliseconds ? FromUnixMilliseconds(*milliseconds) : std::nullopt;
}

/**
 * @brief Normalize fields and subtract the supplied fixed time zone offset.
 * @param fields Borrowed calendar and clock fields.
 * @param offset Offset in minutes east of UTC.
 * @return UTC instant or no value for invalid offset or range.
 */
std::optional<Date> Date::FromFields(
    const DateFields&    fields,
    std::chrono::minutes offset) noexcept {
    if (!IsValidOffset(offset)) {
        return std::nullopt;
    }
    const auto local = Detail::CalendarMilliseconds(fields);
    return local ? FromUnixMilliseconds(*local - offset.count() * Detail::kMillisecondsPerMinute)
                 : std::nullopt;
}

/**
 * @brief Decompose this instant into UTC date and clock fields.
 * @return Calendar fields in UTC.
 */
DateFields Date::GetUtcFields() const noexcept {
    return Detail::CalendarFields(unix_milliseconds_);
}

/**
 * @brief Project the UTC instant into a fixed-offset civil calendar.
 * @param offset Offset east of UTC in minutes.
 * @return Local fields at the offset, or no result if the offset is invalid.
 */
std::optional<DateFields> Date::GetFieldsAtOffset(std::chrono::minutes offset) const noexcept {
    if (!IsValidOffset(offset)) {
        return std::nullopt;
    }
    return Detail::CalendarFields(
        unix_milliseconds_ + offset.count() * Detail::kMillisecondsPerMinute);
}

/**
 * @brief Write the current instant in the UTC ISO form.
 * @return Owned UTC date-time text.
 * @throws std::bad_alloc If result storage cannot be allocated.
 */
std::string Date::ToIsoString() const {
    return FormatIso(GetUtcFields(), {});
}

/**
 * @brief Write date and clock fields followed by their fixed zone offset.
 * @param offset Offset east of UTC in minutes.
 * @return ISO date-time text or no value when the offset is invalid.
 * @throws std::bad_alloc If result storage cannot be allocated.
 */
std::optional<std::string> Date::ToIsoString(std::chrono::minutes offset) const {
    const auto fields = GetFieldsAtOffset(offset);
    return fields ? std::optional(FormatIso(*fields, offset)) : std::nullopt;
}

/**
 * @brief Replace the UTC calendar components and preserve the time of day.
 * @param year Destination full year.
 * @param month Destination month, one-based before balancing.
 * @param day Destination day, one-based before balancing.
 * @return Updated date or no value when outside the supported range.
 */
std::optional<Date> Date::WithUtcDate(std::int32_t year, std::int32_t month, std::int32_t day)
    const noexcept {
    auto fields   = GetUtcFields();
    fields.year_  = year;
    fields.month_ = month;
    fields.day_   = day;
    return FromFields(fields);
}

/**
 * @brief Replace the UTC clock components and normalize overflow.
 * @param hour UTC hour.
 * @param minute UTC minute.
 * @param second UTC second.
 * @param millisecond Fractional second in milliseconds.
 * @return Updated date or no value when outside the supported range.
 */
std::optional<Date> Date::WithUtcTime(
    std::int32_t hour,
    std::int32_t minute,
    std::int32_t second,
    std::int32_t millisecond) const noexcept {
    auto fields         = GetUtcFields();
    fields.hour_        = hour;
    fields.minute_      = minute;
    fields.second_      = second;
    fields.millisecond_ = millisecond;
    return FromFields(fields);
}

/**
 * @brief Add a fixed interval and validate the resulting Unix instant.
 * @param amount Signed elapsed milliseconds.
 * @return Updated date or no value when outside the supported range.
 */
std::optional<Date> Date::Add(std::chrono::milliseconds amount) const noexcept {
    const auto milliseconds =
        CheckedAdd(unix_milliseconds_, static_cast<std::int64_t>(amount.count()));
    return milliseconds ? FromUnixMilliseconds(*milliseconds) : std::nullopt;
}

/**
 * @brief Convert a UTC day count into elapsed milliseconds and add the interval.
 * @param days Signed number of 24-hour days.
 * @return Updated date or no value when outside the supported range.
 */
std::optional<Date> Date::AddUtcDays(std::int64_t days) const noexcept {
    const auto amount = CheckedMultiply(days, Detail::kMillisecondsPerDay);
    return amount ? Add(std::chrono::milliseconds(*amount)) : std::nullopt;
}

/**
 * @brief Shift the UTC month while honoring the selected day overflow rule.
 * @param months Number of months to add or subtract.
 * @param overflow Whether to balance excess days or constrain to the destination month.
 * @return Updated date or no value when outside the supported range.
 */
std::optional<Date> Date::AddUtcMonths(std::int64_t months, Overflow overflow) const noexcept {
    auto       fields = GetUtcFields();
    const auto destination =
        CheckedAdd(std::int64_t{fields.year_} * 12 + fields.month_ - 1, months);
    if (!destination) {
        return std::nullopt;
    }

    // Reject unsupported years before projecting the destination month or modifying fields.
    const auto year          = Detail::FloorDivide(*destination, 12);
    const auto convertedYear = CheckedCast<std::int32_t>(year);
    if (!convertedYear) {
        return std::nullopt;
    }
    fields.year_  = *convertedYear;
    fields.month_ = static_cast<std::int32_t>(*destination - year * 12 + 1);
    if (overflow == Overflow::CONSTRAIN) {
        fields.day_ = std::min(fields.day_, DaysInMonth(fields.year_, fields.month_));
    }
    return FromFields(fields);
}

/**
 * @brief Shift UTC years with the same leap-day handling as the corresponding month shift.
 * @param years Number of years to add or subtract.
 * @param overflow Whether to balance excess days or constrain to the destination month.
 * @return Updated date or no value when the shift exceeds the supported range.
 */
std::optional<Date> Date::AddUtcYears(std::int64_t years, Overflow overflow) const noexcept {
    const auto months = CheckedMultiply(years, std::int64_t{12});
    return months ? AddUtcMonths(*months, overflow) : std::nullopt;
}

}  // namespace XOS::Common
