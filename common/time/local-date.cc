/**
 * @file local-date.cc
 * @brief Converts between Unix timestamps and the host's local calendar.
 */

#include "date.h"
#include "calendar.h"
#include "../numerics/checked-math.h"

#include <algorithm>
#include <cerrno>
#include <ctime>
#include <limits>

namespace XOS::Common {
namespace {

/**
 * @brief Read a native broken-down local time without using shared static storage.
 * @param seconds Unix timestamp in whole seconds.
 * @return Native local fields if the runtime accepts this timestamp.
 */
std::optional<std::tm> ReadLocal(std::int64_t seconds) noexcept {
    const auto time = CheckedCast<std::time_t>(seconds);
    if (!time) {
        return std::nullopt;
    }

    // The secure Windows routine and POSIX reentrant routine use opposite argument orders.
    std::tm local{};
#ifdef _WIN32
    if (localtime_s(&local, &*time) != 0) {
        return std::nullopt;
    }
#elif defined(COMMON_PORTABLE) && !defined(__unix__) && !defined(__APPLE__) && \
    !defined(__wasi__) && !defined(__EMSCRIPTEN__)
    // A generic C runtime may only expose localtime() with shared, mutable storage.
    return std::nullopt;
#else
    if (!localtime_r(&*time, &local)) {
        return std::nullopt;
    }
#endif
    return local;
}

/**
 * @brief Ask the native timezone implementation to resolve one DST interpretation.
 * @param fields Normalized local calendar and clock fields.
 * @param daylight Native tm_isdst hint, -1 for automatic, 0 for standard or 1 for daylight.
 * @return Candidate Unix instant if the native runtime can resolve it.
 */
std::optional<Date> ResolveCandidate(const DateFields& fields, int daylight) noexcept {
    std::tm local{};
    local.tm_year  = fields.year_ - 1900;
    local.tm_mon   = fields.month_ - 1;
    local.tm_mday  = fields.day_;
    local.tm_hour  = fields.hour_;
    local.tm_min   = fields.minute_;
    local.tm_sec   = fields.second_;
    local.tm_isdst = daylight;

    // A time_t of -1 can represent a valid pre-epoch second. Consult errno and round-trip later.
    errno              = 0;
    const auto seconds = std::mktime(&local);
    if (seconds == static_cast<std::time_t>(-1) && errno != 0) {
        return std::nullopt;
    }
    const auto converted = CheckedCast<std::int64_t>(seconds);
    if (!converted) {
        return std::nullopt;
    }
    const auto date = Date::FromUnixSeconds(*converted);
    return date ? date->Add(std::chrono::milliseconds(fields.millisecond_)) : std::nullopt;
}

}  // namespace

/**
 * @brief Normalize local fields and pick the earliest exact match or the closest forward shift.
 * @param fields Borrowed local date and clock fields.
 * @return Resolved instant or no value when the runtime cannot represent the local time.
 */
std::optional<Date> Date::FromLocalFields(const DateFields& fields) noexcept {
    const auto wallTime = Detail::CalendarMilliseconds(fields);
    if (!wallTime) {
        return std::nullopt;
    }
    const auto normalized = Detail::CalendarFields(*wallTime);

    // Test candidates against the native calendar so an inferred offset has to round-trip.
    std::optional<Date> result;
    auto                bestShift = std::numeric_limits<std::int64_t>::max();
    const auto          consider  = [&](std::optional<Date> candidate) noexcept {
        if (!candidate) {
            return;
        }
        const auto local  = candidate->GetLocalFields();
        const auto actual = local ? Detail::CalendarMilliseconds(*local) : std::nullopt;
        if (!actual) {
            return;
        }

        // Exact candidates beat shifted ones. For gap resolution, move forward only.
        const auto shift = *actual - *wallTime;
        if (shift >= 0 && (shift < bestShift || (shift == bestShift && candidate < result))) {
            result    = candidate;
            bestShift = shift;
        }
    };

    // Sample both sides of the wall time to handle transitions even when both offsets
    // use the same DST flag, as can happen after a change in timezone rules.
    const auto offsetAt = [](std::int64_t milliseconds) noexcept {
        return FromUnixMilliseconds(
                   std::clamp(milliseconds, -max_unix_milliseconds_, max_unix_milliseconds_))
            ->GetLocalOffset();
    };
    constexpr auto kProbeWindow = Detail::kMillisecondsPerDay * 2;
    const auto     earlier      = offsetAt(*wallTime - kProbeWindow);
    const auto     later        = offsetAt(*wallTime + kProbeWindow);
    if (earlier) {
        consider(
            FromUnixMilliseconds(*wallTime - earlier->count() * Detail::kMillisecondsPerSecond));
    }
    if (later && later != earlier) {
        consider(FromUnixMilliseconds(*wallTime - later->count() * Detail::kMillisecondsPerSecond));
    }
    if (bestShift != 0) {
        // Consult native normalization when neither sampled offset yielded an exact match.
        for (const int daylight : {-1, 0, 1}) {
            consider(ResolveCandidate(normalized, daylight));
        }
    }
    return result;
}

/**
 * @brief Convert to the system time zone and preserve millisecond precision.
 * @return Local fields or no value when the runtime cannot represent the instant.
 */
std::optional<DateFields> Date::GetLocalFields() const noexcept {
    const auto seconds = GetUnixSeconds();
    const auto local   = ReadLocal(seconds);
    if (!local) {
        return std::nullopt;
    }
    return DateFields{
        .year_        = local->tm_year + 1900,
        .month_       = local->tm_mon + 1,
        .day_         = local->tm_mday,
        .hour_        = local->tm_hour,
        .minute_      = local->tm_min,
        .second_      = local->tm_sec,
        .millisecond_ = static_cast<std::int32_t>(
            unix_milliseconds_ - seconds * Detail::kMillisecondsPerSecond),
        .weekday_ = local->tm_wday,
    };
}

/**
 * @brief Derive the local offset from the actual native calendar fields.
 * @return Seconds east of UTC or no value when native conversion fails.
 */
std::optional<std::chrono::seconds> Date::GetLocalOffset() const noexcept {
    const auto local        = GetLocalFields();
    const auto milliseconds = local ? Detail::CalendarMilliseconds(*local) : std::nullopt;
    if (!milliseconds) {
        return std::nullopt;
    }
    return std::chrono::seconds(
        (*milliseconds - unix_milliseconds_) / Detail::kMillisecondsPerSecond);
}

/**
 * @brief Shift by whole days in the host time zone without adding a fixed 24-hour interval.
 * @param days Signed day count.
 * @return Updated date or no value for unsupported local conversions or range.
 */
std::optional<Date> Date::AddLocalDays(std::int64_t days) const noexcept {
    auto fields = GetLocalFields();
    if (!fields) {
        return std::nullopt;
    }
    const auto day = CheckedAdd(std::int64_t{fields->day_}, days);
    if (!day) {
        return std::nullopt;
    }
    const auto converted = CheckedCast<std::int32_t>(*day);
    if (!converted) {
        return std::nullopt;
    }
    fields->day_ = *converted;
    return FromLocalFields(*fields);
}

}  // namespace XOS::Common
