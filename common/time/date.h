/**
 * @file date.h
 * @brief Represents a validated millisecond instant with calendar operations.
 */

#ifndef COMMON_TIME_DATE_H
#define COMMON_TIME_DATE_H

#include "clock.h"
#include "date-fields.h"

#include <chrono>
#include <compare>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

namespace XOS::Common {

/**
 * @brief An immutable Unix instant with the same millisecond range as JavaScript Date.
 * @details Calendar fields use one-based months and literal full years, including years 0–99.
 *          Offsets are east of UTC. Native local-time conversions depend on the host time zone.
 */
class Date final {
public:

    /**
     * @brief Select how a month or year shift handles a day missing from the destination month.
     */
    enum class Overflow {
        /**
         * @brief Carry excess days into the following month, as JavaScript Date setters do.
         */
        BALANCE,

        /**
         * @brief Restrict the day to the last day of the destination month.
         */
        CONSTRAIN,
    };

    /**
     * @brief Largest supported absolute Unix millisecond timestamp.
     */
    static constexpr std::int64_t max_unix_milliseconds_ = 8'640'000'000'000'000;

    /**
     * @brief Construct an instant at the Unix epoch.
     */
    constexpr Date() noexcept = default;

    /**
     * @brief Capture the current system time as a Date.
     * @return Current millisecond instant, capped at the supported limits for an outlying clock.
     */
    [[nodiscard]] static Date Now() noexcept;

    /**
     * @brief Convert a Unix millisecond timestamp to a Date.
     * @param milliseconds Milliseconds since the Unix epoch.
     * @return Date or an empty optional if the timestamp exceeds the supported range.
     */
    [[nodiscard]] static constexpr std::optional<Date> FromUnixMilliseconds(
        std::int64_t milliseconds) noexcept {
        if (milliseconds < -max_unix_milliseconds_ || milliseconds > max_unix_milliseconds_) {
            return std::nullopt;
        }
        return Date(milliseconds);
    }

    /**
     * @brief Convert whole Unix seconds to a Date.
     * @param seconds Seconds since the Unix epoch.
     * @return Date or an empty optional if the timestamp exceeds the supported range.
     */
    [[nodiscard]] static std::optional<Date> FromUnixSeconds(std::int64_t seconds) noexcept;

    /**
     * @brief Interpret calendar fields in UTC or at a fixed offset.
     * @param fields Date fields. Excess units carry into adjacent calendar units.
     * @param offset Requested offset east of UTC, from -1439 to 1439 minutes.
     * @return Date or an empty optional if the offset or resulting instant is out of range.
     */
    [[nodiscard]] static std::optional<Date> FromFields(
        const DateFields&    fields,
        std::chrono::minutes offset = {}) noexcept;

    /**
     * @brief Interpret fields in the host's configured time zone.
     * @param fields Local calendar fields with overflow normalized before conversion.
     * @return Date or an empty optional when the native time library cannot represent the instant.
     * @details Repeated times use the earlier instant. Missing times advance through the
     *          transition when the native library can resolve the gap.
     */
    [[nodiscard]] static std::optional<Date> FromLocalFields(const DateFields& fields) noexcept;

    /**
     * @brief Parse an ECMAScript-style ISO 8601 date or date-time.
     * @param text Borrowed text with an optional millisecond fraction and UTC offset.
     * @return Date or an empty optional on invalid text or timestamp overflow.
     * @details Date-only inputs use UTC. Date-times with no offset use the system time zone.
     *          Calendar dates must exist. A fractional second may contain one to three digits.
     */
    [[nodiscard]] static std::optional<Date> ParseIso8601(std::string_view text) noexcept;

    /**
     * @brief Determine whether a Gregorian year contains February 29.
     * @param year Full calendar year, including zero and negative years.
     * @return True for Gregorian leap years.
     */
    [[nodiscard]] static constexpr bool IsLeapYear(std::int64_t year) noexcept {
        return year % 4 == 0 && (year % 100 != 0 || year % 400 == 0);
    }

    /**
     * @brief Determine the length of a Gregorian month.
     * @param year Full calendar year.
     * @param month One-based calendar month.
     * @return Days in the month, or zero if the month is outside 1–12.
     */
    [[nodiscard]] static std::int32_t DaysInMonth(std::int32_t year, std::int32_t month) noexcept;

    /**
     * @brief Read the stored millisecond timestamp.
     * @return Milliseconds since the Unix epoch.
     */
    [[nodiscard]] constexpr std::int64_t GetUnixMilliseconds() const noexcept {
        return unix_milliseconds_;
    }

    /**
     * @brief Read the timestamp in whole Unix seconds.
     * @return Seconds since the Unix epoch, rounded down for pre-epoch instants.
     */
    [[nodiscard]] constexpr std::int64_t GetUnixSeconds() const noexcept {
        return std::chrono::floor<std::chrono::seconds>(GetSystemTime()).time_since_epoch().count();
    }

    /**
     * @brief Convert the date to a millisecond system time point.
     * @return System clock instant with no lost precision.
     */
    [[nodiscard]] constexpr SystemTime GetSystemTime() const noexcept {
        return SystemTime(std::chrono::milliseconds(unix_milliseconds_));
    }

    /**
     * @brief Extract Gregorian date and clock fields in UTC.
     * @return UTC fields, including the weekday.
     */
    [[nodiscard]] DateFields GetUtcFields() const noexcept;

    /**
     * @brief Extract date and clock fields at a fixed offset east of UTC.
     * @param offset Requested offset from -1439 to 1439 minutes.
     * @return Calendar fields or an empty optional when the offset is invalid.
     */
    [[nodiscard]] std::optional<DateFields> GetFieldsAtOffset(
        std::chrono::minutes offset) const noexcept;

    /**
     * @brief Extract Gregorian fields in the system time zone.
     * @return Local fields or an empty optional if native conversion fails.
     */
    [[nodiscard]] std::optional<DateFields> GetLocalFields() const noexcept;

    /**
     * @brief Find the host time zone offset at this instant, including daylight saving.
     * @return Seconds east of UTC or an empty optional if native conversion fails.
     */
    [[nodiscard]] std::optional<std::chrono::seconds> GetLocalOffset() const noexcept;

    /**
     * @brief Format UTC using the ISO date-time form with milliseconds and a trailing Z.
     * @return Owned string with a four-digit or expanded signed year.
     * @throws std::bad_alloc If output storage cannot be allocated.
     */
    [[nodiscard]] std::string ToIsoString() const;

    /**
     * @brief Format date-time fields together with their fixed UTC offset.
     * @param offset Requested offset east of UTC, from -1439 to 1439 minutes.
     * @return Owned string or an empty optional for an invalid offset. Zero uses a trailing Z.
     * @throws std::bad_alloc If output storage cannot be allocated.
     */
    [[nodiscard]] std::optional<std::string> ToIsoString(std::chrono::minutes offset) const;

    /**
     * @brief Replace the UTC calendar date, preserving the UTC clock fields.
     * @param year Full destination year.
     * @param month One-based destination month. Excess months are balanced into the year.
     * @param day One-based destination day. Excess days are balanced into adjacent months.
     * @return Updated date or an empty optional on timestamp overflow.
     */
    [[nodiscard]] std::optional<Date>
    WithUtcDate(std::int32_t year, std::int32_t month, std::int32_t day) const noexcept;

    /**
     * @brief Replace the UTC clock fields, balancing excess units across days.
     * @param hour UTC hour.
     * @param minute UTC minute.
     * @param second UTC second.
     * @param millisecond Fractional second in milliseconds.
     * @return Updated date or an empty optional on timestamp overflow.
     */
    [[nodiscard]] std::optional<Date> WithUtcTime(
        std::int32_t hour,
        std::int32_t minute,
        std::int32_t second      = 0,
        std::int32_t millisecond = 0) const noexcept;

    /**
     * @brief Advance or rewind by a fixed elapsed duration.
     * @param amount Signed millisecond interval.
     * @return Updated date or an empty optional on timestamp overflow.
     */
    [[nodiscard]] std::optional<Date> Add(std::chrono::milliseconds amount) const noexcept;

    /**
     * @brief Advance or rewind by whole UTC days of 24 hours.
     * @param days Signed number of calendar days.
     * @return Updated date or an empty optional when outside the supported range.
     */
    [[nodiscard]] std::optional<Date> AddUtcDays(std::int64_t days) const noexcept;

    /**
     * @brief Shift the date while preserving the host's local clock across offset transitions.
     * @param days Signed count of local calendar days.
     * @return Updated date or an empty optional if a local conversion is unavailable.
     */
    [[nodiscard]] std::optional<Date> AddLocalDays(std::int64_t days) const noexcept;

    /**
     * @brief Shift UTC calendar months while preserving UTC clock fields.
     * @param months Signed count of calendar months.
     * @param overflow How to handle missing destination days.
     * @return Updated date or an empty optional when outside the supported range.
     */
    [[nodiscard]] std::optional<Date> AddUtcMonths(
        std::int64_t months,
        Overflow     overflow = Overflow::BALANCE) const noexcept;

    /**
     * @brief Shift UTC calendar years while preserving UTC clock fields.
     * @param years Signed count of calendar years.
     * @param overflow How to handle February 29 outside a leap year.
     * @return Updated date or an empty optional when outside the supported range.
     */
    [[nodiscard]] std::optional<Date> AddUtcYears(
        std::int64_t years,
        Overflow     overflow = Overflow::BALANCE) const noexcept;

    /**
     * @brief Measure the elapsed wall-clock time from an earlier or later date.
     * @param other Instant to subtract from this date.
     * @return Signed millisecond interval from other to this date.
     */
    [[nodiscard]] constexpr std::chrono::milliseconds Difference(Date other) const noexcept {
        return std::chrono::milliseconds(unix_milliseconds_ - other.unix_milliseconds_);
    }

    /**
     * @brief Compare two absolute instants.
     * @param other Instant to compare.
     * @return Relative time ordering.
     */
    [[nodiscard]] constexpr auto operator<=>(const Date& other) const noexcept = default;

private:

    /**
     * @brief Store an already validated timestamp.
     * @param milliseconds Supported Unix milliseconds.
     */
    explicit constexpr Date(std::int64_t milliseconds) noexcept : unix_milliseconds_(milliseconds) {
    }

    /**
     * @brief Signed Unix timestamp in milliseconds.
     */
    std::int64_t unix_milliseconds_ = 0;
};

}  // namespace XOS::Common

#endif  // COMMON_TIME_DATE_H
