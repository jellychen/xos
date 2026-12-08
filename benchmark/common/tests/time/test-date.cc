/**
 * @file test-date.cc
 * @brief Verifies system time conversion and JavaScript-style calendar arithmetic.
 */

#include "../../../../common/time/date.h"
#include "../../../../common/diagnostics/check.h"
#include "../../../../common/functional/scope-exit.h"

#include <array>
#include <chrono>
#include <cstdlib>
#include <ctime>
#include <limits>
#include <optional>
#include <string>
#include <string_view>

#ifdef __APPLE__
#include <TargetConditionals.h>
#endif

namespace XOS::Common::Tests {
namespace {

/**
 * @brief Check conversion at the numeric horizon and across every month of a Gregorian cycle.
 */
void CheckCalendarBoundaries() {
    using namespace std::chrono;

    // The standard civil calendar supplies an independent epoch and weekday calculation.
    for (year y{2000}; y < year{2400}; ++y) {
        for (int monthIndex = 1; monthIndex <= 12; ++monthIndex) {
            const auto monthEnd = y / monthIndex / std::chrono::last;
            const auto dayCount = static_cast<int>(static_cast<unsigned>(monthEnd.day()));
            CHECK(Date::DaysInMonth(static_cast<int>(y), monthIndex) == dayCount);
            const auto expected = sys_days(monthEnd);
            const auto fields   = DateFields{
                  .year_        = static_cast<int>(y),
                  .month_       = monthIndex,
                  .day_         = dayCount,
                  .hour_        = 23,
                  .minute_      = 59,
                  .second_      = 59,
                  .millisecond_ = 999,
            };
            const auto end = Date::FromFields(fields);
            CHECK(
                end &&
                end->GetUnixMilliseconds() ==
                    duration_cast<milliseconds>(expected.time_since_epoch() + days{1}).count() - 1);
            const auto utc = end->GetUtcFields();
            CHECK(utc.year_ == fields.year_ && utc.month_ == fields.month_ && utc.day_ == dayCount);
            CHECK(utc.weekday_ == static_cast<int>(weekday(expected).c_encoding()));
        }
    }

    constexpr auto kLastMinute = minutes(23 * 60 + 59);
    for (const auto millisecondsSinceEpoch :
         {-Date::max_unix_milliseconds_, Date::max_unix_milliseconds_}) {
        const auto date = Date::FromUnixMilliseconds(millisecondsSinceEpoch);
        CHECK(date);
        for (const auto offset : {-kLastMinute, kLastMinute}) {
            const auto fields = date->GetFieldsAtOffset(offset);
            CHECK(fields && Date::FromFields(*fields, offset) == date);
            const auto text = date->ToIsoString(offset);
            CHECK(text && Date::ParseIso8601(*text) == date);
        }
    }
    CHECK(!Date().GetFieldsAtOffset(minutes::max()));
    CHECK(!Date().ToIsoString(minutes::min()));
    CHECK(!Date::FromFields(DateFields{}, minutes(24 * 60)));
    CHECK(!Date::FromFields({.year_ = std::numeric_limits<std::int32_t>::max()}));
    CHECK(!Date::FromFields({.year_ = std::numeric_limits<std::int32_t>::min()}));
}

#if (defined(__APPLE__) && TARGET_OS_OSX) || \
    (defined(__linux__) && !defined(__ANDROID__) && !defined(__OHOS__))
/**
 * @brief Resolve repeated and missing local times with a deterministic POSIX timezone.
 */
void CheckDaylightTransitions() {
    const auto*     old   = std::getenv("TZ");
    const auto      saved = old ? std::optional<std::string>(old) : std::nullopt;
    const ScopeExit restore([&]() noexcept {
        CHECK(saved ? setenv("TZ", saved->c_str(), 1) == 0 : unsetenv("TZ") == 0);
        tzset();
    });
    CHECK(setenv("TZ", "EST5EDT,M3.2.0/2,M11.1.0/2", 1) == 0);
    tzset();

    const auto gap = Date::FromLocalFields(
        {.year_ = 2024, .month_ = 3, .day_ = 10, .hour_ = 2, .minute_ = 30, .millisecond_ = 125});
    CHECK(gap && gap->ToIsoString() == "2024-03-10T07:30:00.125Z");
    CHECK(gap->GetLocalFields()->hour_ == 3);
    const auto fold = Date::FromLocalFields(
        {.year_ = 2024, .month_ = 11, .day_ = 3, .hour_ = 1, .minute_ = 30, .millisecond_ = 125});
    CHECK(fold && fold->ToIsoString() == "2024-11-03T05:30:00.125Z");
    CHECK(gap.value() < fold.value());
    using namespace std::chrono_literals;
    const auto before = Date::FromLocalFields({.year_ = 2024, .month_ = 3, .day_ = 9, .hour_ = 12});
    CHECK(before);
    const auto after = before->AddLocalDays(1);
    CHECK(after && after->Difference(*before) == 23h && after->GetLocalFields()->hour_ == 12);
}
#endif

}  // namespace

/**
 * @brief Exercise timestamp clipping, ISO round-trips, calendar operations and local projection.
 */
void TestDate() {
    using namespace std::chrono_literals;
    using namespace std::string_view_literals;

    // The epoch fixtures cover both sides of zero and JavaScript's representable endpoints.
    constexpr std::array kExamples{
        "1970-01-01T00:00:00.000Z"sv,
        "1969-12-31T23:59:59.999Z"sv,
        "0000-02-29T12:00:00.000Z"sv,
        "2000-02-29T00:00:00.000Z"sv,
        "-000001-12-31T23:59:00.000Z"sv,
        "-271821-04-20T00:00:00.000Z"sv,
        "+275760-09-13T00:00:00.000Z"sv,
    };
    for (const auto text : kExamples) {
        const auto result = Date::ParseIso8601(text);
        CHECK(result && result->ToIsoString() == text);
        CHECK(Date::FromFields(result->GetUtcFields()) == result);
    }

    CHECK(Date::ParseIso8601("1970")->GetUnixMilliseconds() == 0);
    CHECK(Date::ParseIso8601("1970-01")->GetUtcFields().weekday_ == 4);
    CHECK(Date::ParseIso8601("1969-12-31T23:59:59.999Z")->GetUnixSeconds() == -1);
    CHECK(Date::ParseIso8601("1970-01-01T05:30:00+05:30") == Date());
    CHECK(Date().ToIsoString(-90min) == "1969-12-31T22:30:00.000-01:30");
    CHECK(Date::ParseIso8601("2000-02-28T24:00Z")->ToIsoString() == kExamples[3]);
    CHECK(Date::ParseIso8601("1970-01-01T00:00:00.1Z")->GetUnixMilliseconds() == 100);
    CHECK(Date::ParseIso8601("1970-01-01T00:00:00.12Z")->GetUnixMilliseconds() == 120);
    CHECK(Date::ParseIso8601("1969-12-31T23:59-0001") == Date());
    CHECK(
        Date::ParseIso8601("2024-02-15T12:00") ==
        Date::FromLocalFields({.year_ = 2024, .month_ = 2, .day_ = 15, .hour_ = 12}));

    // Reject each incomplete calendar field, delimiter, clock field, and zone suffix.
    constexpr std::array kInvalid{
        ""sv,
        "19/0"sv,
        "2000-"sv,
        "2000-00"sv,
        "2000-01-"sv,
        "2023-02-29"sv,
        "2000-13-01"sv,
        "2000-01-00"sv,
        "-000000-01-01"sv,
        "2000-01-01 00:00"sv,
        "2000-01-01T"sv,
        "2000-01-01T25:00Z"sv,
        "2000-01-01T0000Z"sv,
        "2000-01-01T00:0"sv,
        "2000-01-01T00:60Z"sv,
        "2000-01-01T00:00:"sv,
        "2000-01-01T00:00:00.Z"sv,
        "2000-02-29T24:01Z"sv,
        "2000-02-29T24:00:01Z"sv,
        "2000-02-29T24:00:00.001Z"sv,
        "2000-01-01T00:00ZZ"sv,
        "2000-01-01T00:00+"sv,
        "2000-01-01T00:00+01:"sv,
        "2000-01-01T00:00+24:00"sv,
        "2000-01-01T00:00+01:60"sv,
        "2000-01-01T00:00+01:00Z"sv,
        "2000-01-01T00:00:60Z"sv,
        "2000-01-01T00:00:00.1234Z"sv,
        "+275760-09-13T00:00:00.001Z"sv,
        "-271821-04-19T23:59:59.999Z"sv,
    };
    for (const auto text : kInvalid) {
        CHECK(!Date::ParseIso8601(text));
    }

    CHECK(Date::DaysInMonth(1900, 2) == 28 && Date::DaysInMonth(2000, 2) == 29);
    CHECK(
        Date::FromFields({.year_ = 2024, .month_ = 0, .day_ = 0})->ToIsoString() ==
        "2023-11-30T00:00:00.000Z");
    const auto january = *Date::ParseIso8601("2024-01-31T12:00Z");
    CHECK(january.AddUtcMonths(1)->ToIsoString() == "2024-03-02T12:00:00.000Z");
    CHECK(
        january.AddUtcMonths(1, Date::Overflow::CONSTRAIN)->ToIsoString() ==
        "2024-02-29T12:00:00.000Z");
    CHECK(january.AddUtcMonths(-1)->ToIsoString() == "2023-12-31T12:00:00.000Z");
    CHECK(january.WithUtcTime(-1, 0)->ToIsoString() == "2024-01-30T23:00:00.000Z");
    CHECK(
        january.WithUtcDate(2024, 2, 29)->AddUtcYears(1)->ToIsoString() ==
        "2025-03-01T12:00:00.000Z");
    CHECK(january.AddUtcDays(1)->Difference(january) == 24h);
    CHECK(!january.AddUtcMonths(std::numeric_limits<std::int64_t>::min()));
    CHECK(!january.AddUtcDays(std::numeric_limits<std::int64_t>::max()));
    CHECK(!Date::FromUnixSeconds(std::numeric_limits<std::int64_t>::max()));

    // A contemporary local projection should be reversible outside any repeated DST hour.
    const auto noon   = *Date::ParseIso8601("2024-02-15T12:00:00Z");
    const auto local  = noon.GetLocalFields();
    const auto offset = noon.GetLocalOffset();
    CHECK(local && offset && Date::FromLocalFields(*local) == noon);
    CHECK(noon.AddLocalDays(0) == noon);
    CHECK(!noon.AddLocalDays(std::numeric_limits<std::int64_t>::max()));
    CHECK(!noon.AddLocalDays(std::numeric_limits<std::int32_t>::max()));
    CHECK(!Date::FromLocalFields({.year_ = std::numeric_limits<std::int32_t>::max()}));
    const auto now       = Date::Now();
    const auto timestamp = GetUnixTimestampMilliseconds();
    CHECK(now.GetUnixMilliseconds() > 0 && timestamp > 0);
    CHECK(GetUnixTimestamp() > 0 && GetSystemTime().time_since_epoch() > 0ms);
    CheckCalendarBoundaries();
#if (defined(__APPLE__) && TARGET_OS_OSX) || \
    (defined(__linux__) && !defined(__ANDROID__) && !defined(__OHOS__))
    CheckDaylightTransitions();
#endif
}

}  // namespace XOS::Common::Tests
