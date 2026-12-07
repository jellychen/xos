/**
 * @file test-date.cc
 * @brief Verifies system time conversion and JavaScript-style calendar arithmetic.
 */

#include "../../../../common/time/date.h"
#include "../../../../common/diagnostics/check.h"

#include <array>
#include <chrono>
#include <limits>
#include <string_view>

namespace XOS::Common::Tests {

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

    constexpr std::array kInvalid{
        ""sv,
        "2023-02-29"sv,
        "2000-13-01"sv,
        "2000-01-00"sv,
        "-000000-01-01"sv,
        "2000-02-29T24:00:01Z"sv,
        "2000-01-01T00:00+24:00"sv,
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
    const auto now       = Date::Now();
    const auto timestamp = GetUnixTimestampMilliseconds();
    CHECK(now.GetUnixMilliseconds() > 0 && timestamp > 0);
    CHECK(GetUnixTimestamp() > 0 && GetSystemTime().time_since_epoch() > 0ms);
}

}  // namespace XOS::Common::Tests
